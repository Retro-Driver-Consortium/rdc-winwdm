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
 * same synthetic images. The NDIS 5.1 transaction checks call order and
 * final state over a journal and a disabled-adapter record. The KMDF commands run over a fake registry that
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
    const char *path = "Program Files\\WdmKit\\WKN51.SYS";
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
    args[3] = "Program Files\\WdmKit\\WKN51.SYS";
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
    CHECK(!strcmp(line, "PROBE FILE Program Files\\WdmKit\\WKN51.SYS ATTR=0000002A\n"));
    HcProbeFileLine(line, sizeof(line), "WKN51.SYS", HC_PROBE_INVALID_ATTR, 2);
    CHECK(!strcmp(line, "PROBE FILE WKN51.SYS ERROR=2\n"));
    HcProbeFileLine(line, sizeof(line), path, HC_PROBE_INVALID_ATTR, 3);
    CHECK(!strcmp(line, "PROBE FILE Program Files\\WdmKit\\WKN51.SYS ERROR=3\n"));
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
    CHECK(HcParseHostCap(WKVC_NDIS, "5.1", &level) && level == 0x501u);
    CHECK(!HcHostCapLevel(WKVC_WDM, 0x600u) && HcHostCapLevel(WKVC_WDM, 0x110u));
    CHECK(HcHostCapLevel(WKVC_NDIS, 0x500u) && HcHostCapLevel(WKVC_NDIS, 0x600u) && HcHostCapLevel(WKVC_NDIS, 0x614u) && !HcHostCapLevel(WKVC_NDIS, 0x615u));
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

/* The staged copy is never the final name, and the move is the call that is not told to replace. */
static void gateSourceCases(const char *text);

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
    CHECK(strstr(text, "result = hc95SingleExit(mode, result);"));
    {
        const char *leaf = strrchr(path, '/');
        char sibling[4096];
        size_t dir = leaf ? (size_t)(leaf + 1 - path) : 0;
        CHECK(dir + sizeof("hostctl_ndis6_win.h") <= sizeof(sibling));
        if (dir + sizeof("hostctl_ndis6_win.h") <= sizeof(sibling)) {
            memcpy(sibling, path, dir);
            strcpy(sibling + dir, "hostctl_ndis6_win.h");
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
    CHECK(strstr(text, "HcNdis51InUse(&ops, names, sizeof(names), what, sizeof(what))") != NULL);
    CHECK(strstr(text, "!stricmp(argv[2], \"inuse\")") != NULL);
    CHECK(strstr(text, "!stricmp(argv[1], \"probe\")) return probe(argc, argv);") != NULL);
    {
        const char *take = strstr(text, "static int ndis51TransactionTake(");
        const char *drop = take ? strstr(take, "static void ndis51TransactionDrop(") : NULL;
        const char *mutex = take ? strstr(take, "CreateMutex(NULL, FALSE, \"Global\\\\WINWDM-NDIS51-Transaction\")") : NULL;
        const char *wait = take ? strstr(take, "WaitForSingleObject(*mutex, 60000)") : NULL;
        const char *owned = wait ? strstr(wait, "if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) return 0;") : NULL;
        const char *timeout = wait ? strstr(wait, "if (wait == WAIT_TIMEOUT)") : NULL;
        const char *code = timeout ? strstr(timeout, "result = 6;") : NULL;
        CHECK(mutex && wait && owned && timeout && code && drop && mutex < wait && owned < timeout && code < drop);
        CHECK(!strstr(text, "GetEnvironmentVariable"));
        CHECK(!strstr(text, "WINWDM_NDIS51_TRANSACTION"));
    }
    {
        const char *decl = strstr(text, "static int ndis51Transact(int argc, char **argv);");
        const char *entry = decl ? strstr(decl + 1, "static int ndis51Transact(") : NULL;
        const char *end = entry ? strstr(entry, "\n}") : NULL;
        const char *run = entry ? strstr(entry, "HcNdis51TransactMachine(&ops, &machine,") : NULL;
        const char *take = NULL, *at = entry, *again, *drop, *pass;
        /* The transaction's own lock is the last taken before it runs. */
        while (at && run && (at = strstr(at, "ndis51TransactionTake(&transaction, 0)")) != NULL && at < run) take = at++;
        again = take ? strstr(take + 1, "ndis51TransactionTake(") : NULL;
        drop = run ? strstr(run, "ndis51TransactionDrop(transaction);") : NULL;
        pass = take ? strstr(take, "if (result) return HcNdis51LockExit(command, result);") : NULL;
        CHECK(end && take && pass && run && drop && take < pass && pass < run && run < drop && drop < end);
        CHECK(end && (!again || again > end));
    }
    {
        const char *entry = strstr(text, "static int ndis51(int argc, char **argv)");
        const char *version = entry ? strstr(entry, "!stricmp(argv[2], \"version\")") : NULL;
        const char *devices = version ? strstr(version, "!stricmp(argv[2], \"devices\")") : NULL;
        const char *take = version ? strstr(version, "ndis51TransactionTake(&transaction, win9x)") : NULL;
        const char *run = version ? strstr(version, "ndis51Version(argv[3], argv[4])") : NULL;
        const char *drop = run ? strstr(run, "ndis51TransactionDrop(transaction);") : NULL;
        CHECK(take && run && drop && devices && take < run && drop < devices);
    }
    {
        const char *entry = strstr(text, "static int ndis51(int argc, char **argv)");
        const char *devices = entry ? strstr(entry, "!stricmp(argv[2], \"devices\")") : NULL;
        const char *gate = devices ? strstr(devices, "(version & 0x8000ffffUL) != 5") : NULL;
        const char *take = gate ? strstr(gate, "ndis51TransactionTake(&transaction, 0)") : NULL;
        const char *call = take ? strstr(take, "result = ndis51Devices(") : NULL;
        const char *drop = call ? strstr(call, "ndis51TransactionDrop(transaction);") : NULL;
        const char *adopt = devices ? strstr(devices, "release = !stricmp(argv[2], \"release\")") : NULL;
        CHECK(gate && take && call && drop && adopt && drop < adopt);
    }
    {
        /* Case "standalone enable with pending journal": the devices branch
         * refuses while a journal is pending, checked under the mutex. */
        const char *entry = strstr(text, "static int ndis51(int argc, char **argv)");
        const char *devices = entry ? strstr(entry, "!stricmp(argv[2], \"devices\")") : NULL;
        const char *take = devices ? strstr(devices, "ndis51TransactionTake(&transaction, 0)") : NULL;
        const char *call = take ? strstr(take, "ndis51Devices(argv[3]") : NULL;
        const char *pending = take ? strstr(take, "ndis51PendingRefused(") : NULL;
        int ok = call && pending && pending < call;
        if (!ok)
            printf("case \"standalone enable with pending journal\": no ndis51PendingRefused( between "
                   "ndis51TransactionTake(&transaction, 0) and ndis51Devices(argv[3] in the devices branch\n");
        CHECK(ok);
    }
    {
        /* The version and adopt/release branches refuse a pending journal and
         * a removal under the mutex, before the change; 9x has neither. */
        const char *entry = strstr(text, "static int ndis51(int argc, char **argv)");
        const char *version = entry ? strstr(entry, "!stricmp(argv[2], \"version\")") : NULL;
        const char *takeV = version ? strstr(version, "ndis51TransactionTake(&transaction, win9x)") : NULL;
        const char *pendingV = takeV ? strstr(takeV, "ndis51PendingRefused(") : NULL;
        const char *removalV = takeV ? strstr(takeV, "ndis51RemovalRefused(") : NULL;
        const char *runV = takeV ? strstr(takeV, "ndis51Version(argv[3], argv[4])") : NULL;
        const char *devices = entry ? strstr(entry, "!stricmp(argv[2], \"devices\")") : NULL;
        const char *takeD = devices ? strstr(devices, "ndis51TransactionTake(&transaction, 0)") : NULL;
        const char *removalD = takeD ? strstr(takeD, "ndis51RemovalRefused(") : NULL;
        const char *runD = takeD ? strstr(takeD, "ndis51Devices(argv[3]") : NULL;
        const char *gate = entry ? strstr(entry, "release = !stricmp(argv[2], \"release\")") : NULL;
        const char *takeA = gate ? strstr(gate, "if (ndis51TransactionTake(&transaction, win9x)) return 1;") : NULL;
        const char *pendingA = takeA ? strstr(takeA, "!win9x && (ndis51RemovalRefused() || ndis51PendingRefused())") : NULL;
        const char *dropA = pendingA ? strstr(pendingA, "ndis51TransactionDrop(transaction);") : NULL;
        const char *runA = takeA ? strstr(takeA, "adoptionApply(&HcNdis51Desc, argv[3], release, win2000)") : NULL;
        const char *body = strstr(text, "static int ndis51PendingRefused(void)");
        const char *bodyEnd = body ? strstr(body, "\n}") : NULL;
        const char *read = body ? strstr(body, "ndisJournalRead(NULL, &j)") : NULL;
        const char *orphan = body ? strstr(body, "!*j.service && !*j.op && !*j.level && !*j.phase && !*j.copy && !*j.copyId") : NULL;
        int ok = pendingV && removalV && runV && pendingV < runV && removalV < runV &&
                 removalD && runD && removalD < runD && pendingA && dropA && runA && dropA < runA &&
                 read && orphan && bodyEnd && read < bodyEnd && orphan < bodyEnd;
        if (!ok)
            printf("case \"standalone change with pending journal or removal\": a standalone NT branch "
                   "does not refuse under the mutex before its change\n");
        CHECK(ok);
    }
    {
        /* The removal marker may already exist even when access is denied. */
        const char *body = strstr(text, "static int ndis51RemovalActive(void)");
        const char *end = body ? strstr(body, "\n}") : NULL;
        const char *name = body ? strstr(body, "CreateMutex(NULL, FALSE, \"Global\\\\WINWDM-NDIS51-Removal\")") : NULL;
        const char *denied = name ? strstr(name, "if (!marker) return GetLastError() == ERROR_ACCESS_DENIED;") : NULL;
        const char *exists = denied ? strstr(denied, "GetLastError() == ERROR_ALREADY_EXISTS") : NULL;
        const char *close = exists ? strstr(exists, "CloseHandle(marker);") : NULL;
        const char *transact = strstr(text, "static int ndisTransactRemoving(void *context)");
        const char *active = transact ? strstr(transact, "return ndis51RemovalActive();") : NULL;
        const char *opsAt = transact ? strstr(transact, "ndisTransactRemoving, ndisTransactInUse") : NULL;
        const char *inuse = strstr(text, "static int ndisTransactInUse(void *context, int always)");
        const char *flag = inuse ? strstr(inuse, "ndis51 = ndisMarkRead(key, \"Ndis51\");") : NULL;
        const char *scan = flag ? strstr(flag, "return ndis51InUse();") : NULL;
        CHECK(end && name && denied && exists && close && close < end);
        CHECK(active && opsAt && active < opsAt && flag && scan && scan < opsAt);
    }
    {
        /* Case "uninstall on a newer system with a mark left": the uninstall
         * scan reads both of the kit's marks, Ndis51 and Ndis51K, and skips
         * the scan only when both are absent. */
        const char *inuse = strstr(text, "static int ndisTransactInUse(void *context, int always)");
        const char *end = inuse ? strstr(inuse, "\n}") : NULL;
        const char *first = inuse ? strstr(inuse, "ndis51 = ndisMarkRead(key, \"Ndis51\");") : NULL;
        const char *second = inuse ? strstr(inuse, "ndis51k = ndisMarkRead(key, \"Ndis51K\");") : NULL;
        const char *skip = second ? strstr(second, "if (!HcNdis51MarksScan(ndis51, ndis51k)) return 0;") : NULL;
        const char *scan = skip ? strstr(skip, "return ndis51InUse();") : NULL;
        const char *reader = strstr(text, "static int ndisMarkRead(HKEY key, const char *name)");
        const char *readerEnd = reader ? strstr(reader, "\n}") : NULL;
        const char *absent = reader ? strstr(reader, "if (ndisMissing(error)) return 0;") : NULL;
        const char *set = reader ? strstr(reader, "if (error == ERROR_SUCCESS && value == 1) return 1;") : NULL;
        const char *other = set ? strstr(set, "return -1;") : NULL;
        int ok = end && first && second && first < second && skip && scan && scan < end &&
                 readerEnd && absent && set && other && other < readerEnd;
        if (!ok)
            printf("case \"uninstall on a newer system with a mark left\": the uninstall scan does not read "
                   "both Ndis51 and Ndis51K, or skips the scan with a mark there\n");
        CHECK(ok);
    }
    {
        /* On an unsupported system uninstall and scan check the journal and
         * owner, then scan, under the transaction mutex (HcNdis51Elsewhere).
         * The usage lists exit 7. */
        const char *usage = strstr(text, "static void ndis51Usage(void)");
        const char *usageEnd = usage ? strstr(usage, "\n}") : NULL;
        const char *listed = usage ? strstr(usage, "HOSTCTL ndis51 transact uninstall") : NULL;
        const char *seven = usage ? strstr(usage, "7 a miniport is still adopted or the services could not be read") : NULL;
        const char *parse = strstr(text, "!stricmp(argv[3], \"uninstall\")) command = HC_N51_UNINSTALL;");
        const char *gate = parse ? strstr(parse, "if ((command == HC_N51_UNINSTALL || command == HC_N51_SCAN) &&") : NULL;
        const char *systems = gate ? strstr(gate, "version != 5 && version != 0x0105 && version != 0x0205) {") : NULL;
        const char *end = gate ? strstr(gate, "\n    }") : NULL;
        const char *context = gate ? strstr(gate, "elsewhere.context = &allowEmptyOp;") : NULL;
        const char *take = context ? strstr(context, "result = ndis51TransactionTake(&transaction, 0);") : NULL;
        const char *pass = take ? strstr(take, "if (result) return HcNdis51LockExit(command, result);") : NULL;
        const char *run = pass ? strstr(pass, "result = HcNdis51Elsewhere(&elsewhere, command);") : NULL;
        const char *drop = run ? strstr(run, "ndis51TransactionDrop(transaction);") : NULL;
        const char *journal = gate ? strstr(gate, "ndisJournalRead(") : NULL;
        int ok = systems && context && take && pass && run && drop && end && systems < context && drop < end &&
                 (!journal || journal > end);
        CHECK(usageEnd && listed && seven && listed < usageEnd && seven < usageEnd);
        if (!ok)
            printf("case \"uninstall on a newer system with a mark left\": the unsupported-system branch does "
                   "not run HcNdis51Elsewhere under the transaction mutex\n");
        CHECK(ok);
    }
    {
        /* transact scan: listed, parsed with no service, the scan run with
         * ALWAYS whatever the kit's Ndis51 mark says. */
        const char *usage = strstr(text, "static void ndis51Usage(void)");
        const char *usageEnd = usage ? strstr(usage, "\n}") : NULL;
        const char *listed = usage ? strstr(usage, "\"HOSTCTL ndis51 transact scan\\n\"") : NULL;
        const char *parse = strstr(text, "else if (argc == 4 && !stricmp(argv[3], \"scan\")) command = HC_N51_SCAN;");
        const char *noName = parse ? strstr(parse, "command != HC_N51_RECOVER && command != HC_N51_UNINSTALL && command != HC_N51_SCAN") : NULL;
        const char *inuse = strstr(text, "static int ndisTransactInUse(void *context, int always)");
        const char *always = inuse ? strstr(inuse, "if (always) return ndis51InUse();") : NULL;
        const char *flag = inuse ? strstr(inuse, "ndis51 = ndisMarkRead(key, \"Ndis51\");") : NULL;
        int ok = usageEnd && listed && listed < usageEnd && noName && always && flag && always < flag;
        if (!ok)
            printf("case \"transact scan\": the command is not listed, parsed or dispatched to an unconditional scan\n");
        CHECK(ok);
    }
    {
        /* The same case: the transaction's apply maps a core result of -1 to 4. */
        const char *apply = strstr(text, "static int ndisTransactApply(");
        const char *end = apply ? strstr(apply, "\n}") : NULL;
        const char *mapped = apply ? strstr(apply, "coreResult < 0 ? 4") : NULL;
        const char *helper = apply ? strstr(apply, "HcAdoptApplyResult(") : NULL;
        int ok = end && ((mapped && mapped < end) || (helper && helper < end));
        if (!ok)
            printf("case \"standalone enable with pending journal\": ndisTransactApply does not map a core "
                   "result of -1 to 4 (no coreResult < 0 ? 4 or HcAdoptApplyResult( in it)\n");
        CHECK(ok);
    }
    {
        /* Case "journal for a service that is not in the registry": settle on
         * a service whose key is gone is original (1), and the message names
         * the journaled copy for deletion by hand. */
        const char *open = strstr(text, "r = RegOpenKey(HKEY_LOCAL_MACHINE, service, &keys.service);");
        const char *gone = open ? strstr(open, "if (settle && (r == ERROR_FILE_NOT_FOUND || r == ERROR_PATH_NOT_FOUND)) {") : NULL;
        const char *said = gone ? strstr(gone, "settle: the service no longer exists; nothing to settle") : NULL;
        const char *named = said ? strstr(said, "if (journalCopy && *journalCopy)") : NULL;
        const char *byHand = named ? strstr(named, "from System32\\\\Drivers by hand if it is the kit's stub copy") : NULL;
        const char *one = byHand ? strstr(byHand, "coreResult = 1;") : NULL;
        const char *jump = one ? strstr(one, "goto removeMark;") : NULL;
        const char *parameters = open ? strstr(open, "RegOpenKey(keys.service, \"Parameters\", &keys.parameters)") : NULL;
        int ok = jump && parameters && jump < parameters;
        if (!ok)
            printf("case \"journal for a service that is not in the registry\": adoptionCore's settle does not "
                   "report a missing service key as original\n");
        CHECK(ok);
    }
    {
        const char *mutex = strstr(text, "CreateMutex(NULL, FALSE, \"Global\\\\WINWDM-NDIS51-Devices\")");
        const char *wait = mutex ? strstr(mutex, "WaitForSingleObject(") : NULL;
        const char *decl = strstr(text, "static int ndis51Devices(const char *name, int enable);");
        const char *body = decl ? strstr(decl + 1, "static int ndis51Devices(") : NULL;
        const char *end = body ? strstr(body, "\n}") : NULL;
        const char *take = body ? strstr(body, "ndis51TransactionTake(") : NULL;
        CHECK(body && mutex && wait && end && body < mutex && wait < end);
        CHECK(wait && strstr(wait, "WaitForSingleObject(mutex, 60000)") == wait);
        CHECK(end && (!take || take > end));
    }
    {
        const char *enable = strstr(text, "static unsigned long ndisDeviceEnable(");
        const char *end = enable ? strstr(enable, "static const char ndisDisabledValue") : NULL;
        const char *normal = enable ? strstr(enable, "d->locate(&node, id, 0)") : NULL;
        const char *missing = normal ? strstr(normal, "error == 0x0d") : NULL;
        const char *phantom = missing ? strstr(missing, "d->locate(&node, id, 1)") : NULL;
        const char *message = phantom ? strstr(phantom, "is not present; plug it in and run enable again") : NULL;
        const char *gone = message ? strstr(message, "if (error == 0x0d) *gone = 1;") : NULL;
        const char *status = enable ? strstr(enable, "if (!disabled) return 0;") : NULL;
        CHECK(end && normal && missing && phantom && message && gone && gone < end);
        CHECK(end && status && status < end);
        CHECK(strstr(text, "d->id(d->device.DevInst, id, HC_NDIS51_ID_CAP + 1, 0)") != NULL);
        CHECK(strstr(text, "id[HC_NDIS51_ID_CAP] = 0;") != NULL);
    }
    {
        const char *write = strstr(text, "static unsigned long ndisDeviceWrite(");
        const char *end = write ? strstr(write, "static int ndisDeviceCompare(") : NULL;
        const char *value = write ? strstr(write, "RegDeleteValue(key, ndisDisabledValue)") : NULL;
        const char *remove = write ? strstr(write, "RegDeleteKey(") : NULL;
        CHECK(end && value && value < end && (!remove || remove > end));
    }
    CHECK(strstr(text, "getClass(&net, NULL, NULL, DIGCF_PRESENT)") != NULL);
    CHECK(strstr(text, "SPDRP_SERVICE, &type") != NULL);
    CHECK(strstr(text, "(status & DN_HAS_PROBLEM) && problem == CM_PROB_DISABLED") != NULL);
    CHECK(strstr(text, "GetProcAddress(cfg, \"CM_Disable_DevNode\")") != NULL);
    CHECK(strstr(text, "GetProcAddress(cfg, \"CM_Enable_DevNode\")") != NULL);
    CHECK(strstr(text, "ndisDisabledValue[] = \"WkNdis51Disabled\"") != NULL);
    CHECK(strstr(text, "RegSetValueEx(key, ndisDisabledValue, 0, REG_MULTI_SZ") != NULL);
    CHECK(strstr(text, "r == ERROR_NO_MORE_ITEMS ? 0 : -1") != NULL);
    CHECK(strstr(text, "r == ERROR_FILE_NOT_FOUND ? 0 : -1") != NULL);
    CHECK(strstr(text, "RegQueryValueEx(k->parameters, \"WkNdis51Image\"") != NULL);
    /* The native-load check (record 0044, section 3.4): dispatched, read from
     * the live module list and the importer's folder, using the service's
     * Start and the device instances. Release runs
     * it on Windows 2000 before the release's own writes. */
    CHECK(strstr(text, "!stricmp(argv[2], \"native\")) return ndis51Native(argc == 4 ? argv[3] : NULL);") != NULL);
    CHECK(strstr(text, "HcNdis51Native(&ops, drivers, names, sizeof(names), what, sizeof(what))") != NULL);
    CHECK(strstr(text, "strcat(path, inDrivers ? \"\\\\Drivers\\\\\" : \"\\\\\");") != NULL);
    CHECK(strstr(text, "ops->loaded.sameDirectory = nativeSameDirectory;") != NULL);
    CHECK(strstr(text, "GetProcAddress(kernel, \"GetFileInformationByHandle\")") != NULL);
    CHECK(strstr(text, "FILE_FLAG_BACKUP_SEMANTICS") != NULL);
    CHECK(strstr(text, "ops->loaded.next = nativeLoadedNext;") != NULL);
    CHECK(strstr(text, "ops->loaded.read = nativeModuleFile;") != NULL);
    CHECK(strstr(text, "GetProcAddress(ntdll, \"NtQuerySystemInformation\")") != NULL);
    {
        const char *snapshot = strstr(text, "static int nativeLoadModules(");
        const char *lookup = snapshot ? strstr(snapshot,
            "GetProcAddress(kernel, \"GetSystemWindowsDirectoryA\")") : NULL;
        const char *fallback = lookup ? strstr(lookup, "if (!windowsDirectory)") : NULL;
        const char *legacy = fallback ? strstr(fallback,
            "GetProcAddress(kernel, \"GetWindowsDirectoryA\")") : NULL;
        const char *use = snapshot ? strstr(snapshot, "windowsDirectory(keys->windows,") : NULL;
        CHECK(lookup && fallback && legacy && use && legacy < use);
        CHECK(strstr(text, "GetSystemWindowsDirectoryA(") == NULL);
    }
    {
        const char *native = strstr(text, "static int ndis51Native(");
        const char *release = strstr(text, "static int ndis51NativeRelease(");
        const char *gate = native ? strstr(native, "if (!nativeHostSupported())") : NULL;
        const char *ops = native ? strstr(native, "if (!nativeOps(") : NULL;
        CHECK(gate && ops && release && gate < ops && ops < release);
        gate = release ? strstr(release, "if (!nativeHostSupported())") : NULL;
        ops = release ? strstr(release, "if (!nativeOps(") : NULL;
        CHECK(gate && ops && gate < ops);
    }
    CHECK(strstr(text, "GetProcAddress(kernel, \"IsWow64Process\")") != NULL);
    CHECK(strstr(text, "IsWow64Process(") == NULL);
    CHECK(strstr(text, "release refused: could not read the system directory") != NULL);
    CHECK(strstr(text, "release refused: could not read the Services key") != NULL);
    CHECK(strstr(text, "release refused: %s\" NATIVE_REFUSAL") != NULL);
    CHECK(strstr(text, "release refused: could not establish native-load state") != NULL);
    CHECK(strstr(text, "kept adopted: ") == NULL);
    CHECK(strstr(text, "RegQueryValueEx(k->service, \"Start\", NULL, &type, (BYTE *)&value, &size)") != NULL);
    CHECK(strstr(text, "if (r == ERROR_MORE_DATA && (type == REG_SZ || type == REG_EXPAND_SZ)) return HC_STRING_LONG;") != NULL);
    CHECK(strstr(text, "r = RegEnumKey(key, index, name, capacity);") != NULL);
    {
        /* The standalone release on Windows 2000 runs the native-load check
         * under the transaction lock, before the adoption core. */
        const char *take = strstr(text, "    if (ndis51TransactionTake(&transaction, win9x)) return 1;\r\n    /* 9x keeps no journal");
        const char *gate = take ? strstr(take, "    if (release && win2000) {") : NULL;
        const char *check = gate ? strstr(gate, "        result = ndis51NativeRelease(argv[3]);") : NULL;
        const char *propagate = check ? strstr(check, "            ndis51TransactionDrop(transaction);\r\n            return result;") : NULL;
        const char *apply = propagate ? strstr(propagate, "adoptionApply(&HcNdis51Desc, argv[3], release, win2000);") : NULL;
        CHECK(take && gate && check && propagate && apply);
    }
    /* Only the explicit version command writes an adapter override. */
    p = strstr(text, "static int ndis51Version(");
    CHECK(p && strstr(p, "HcNdis51VersionKey(") &&
          strstr(p, "RegSetValueEx(key, \"WkNdis51ReportVersion\", 0, REG_DWORD"));
    /* The machine-wide level is touched only by the transaction's level
     * operations, under the lock (record 0044, section 3.2.1). */
    {
        const char *readOp = strstr(text, "static int ndisMachineRead(void *context, char *prior)");
        const char *writeOp = strstr(text, "static int ndisMachineWrite(void *context, const char *value)");
        const char *opsEnd = writeOp ? strstr(writeOp, "\n}") : NULL;
        const char *at = text;
        int outside = 0;
        while ((at = strstr(at, "\"Ndis51ReportVersion\"")) != NULL) {
            if (!readOp || !opsEnd || at < readOp || at > opsEnd) outside = 1;
            ++at;
        }
        CHECK(readOp && writeOp && opsEnd && readOp < writeOp && !outside);
        p = strstr(text, "static int ndisJournalRead(void *context, HcNdis51Journal *j)\r\n{");
        CHECK(p && strstr(p, "!HcNdis51JournalValueValid(i, values[i])") &&
              strstr(p, "!HcNdis51JournalValueValid(i, values[i])") < strstr(p, "\n}"));
        /* Setup's migration of the override runs inside the level write. */
        CHECK(strstr(text, "HcNdis51Machine machine = { NULL, ndisMachineRead, ndisMachineWrite, NULL, "
                           "ndisMachineReadOverride,\r\n                                ndisMachineWriteOverride };")
              != NULL);
    }
    /* The WDM 1.20 stubs are dispatched the same way, on Windows 2000, and
     * the 2000 key choice is taken from the major version. */
    CHECK(strstr(text, "HcWdm120InUse(&ops, names, sizeof(names), what, sizeof(what))") != NULL);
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
        const char *copy = host ? strstr(host, "CopyFile(full, target, FALSE)") : NULL;
        const char *key = copy ? strstr(copy, "RegCreateKey(HKEY_LOCAL_MACHINE, key, &h)") : NULL;
        const char *import = key ? strstr(key, "infImportHeld(held, &infRegistry, stdout);") : NULL;
        CHECK(start && hold && host && copy && key && import);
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
        }
        {
            /* A command given WDMHOST as its service refuses it from Windows 2000 on before it
             * makes the service or writes under its key. */
            static const struct { const char *head, *refuse, *write; } sites[] = {
                { "static int serviceLoad(const char *name)",
                  "if (HcHostServiceRefused(name, GetVersion())) {", "CreateService(" },
                { "static int ndis6Image(HcNdis6Action action,",
                  "if (action == HC_NDIS6_IMAGE && HcHostServiceRefused(argv[3], GetVersion())) {", "RegCreateKey(" },
                { "static int wdm120Stubs(int argc, char **argv)",
                  "if (!release && HcHostServiceRefused(argv[3], GetVersion())) {", "adoptionApply(" },
                { "static int ndis51(int argc, char **argv)",
                  "if (!release && HcHostServiceRefused(argv[3], version)) {", "/* 9x keeps no journal and no removal marker. */" },
                { "HcNdis51Machine machine = { NULL, ndisMachineRead,",
                  "if (command == HC_N51_ADOPT && HcHostServiceRefused(name, version)) {", "HcNdis51TransactMachine(" },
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
        const char *ndis = strstr(text, "static int ndis51(int argc, char **argv)");
        const char *net = ndis ? strstr(ndis, "ndis51Net(argv[3], release)") : NULL;
        const char *gate = ndis ? strstr(ndis, "ndis51 adopt is for Windows 2000 only, release for Windows 2000, XP and Server 2003") : NULL;
        const char *takeNdis = gate ? strstr(gate, "if (ndis51TransactionTake(&transaction, win9x)) return 1;") : NULL;
        const char *ndisCall = ndis ? strstr(ndis, "adoptionApply(&HcNdis51Desc, argv[3], release, win2000)") : NULL;
        const char *dropNdis = ndisCall ? strstr(ndisCall, "ndis51TransactionDrop(transaction);") : NULL;
        const char *endNdis = ndis ? strstr(ndis, "static int wdm120InUse(") : NULL;
        const char *gateExit = gate ? strstr(gate, "return 2;") : NULL;
        /* The wdm120 command: Windows 2000, XP, Server 2003 and Vista. */
        const char *version = strstr(text, "DWORD ntVersion = GetVersion() & 0x8000ffffUL;");
        const char *laterRelease = strstr(text, "ntVersion != 5 && ntVersion != 0x0105 && ntVersion != 0x0205 && ntVersion != 0x0006");
        const char *only = strstr(text, "wdm120 adopt, release and inuse are for Windows 2000, XP, Server 2003 and Vista");
        const char *call = strstr(text, "return adoptionApply(&HcWdm120Desc, argv[3], release, win2000);");
        const char *vista = only ? strstr(only, "if (ntVersion == 0x0006 && HcWks600VistaProtected(argv[3]))") : NULL;
        const char *resolve = apply ? strstr(apply, "GetProcAddress(advapi, \"LockServiceDatabase\")") : NULL;
        const char *lock = apply ? strstr(apply, "if (scm) lock = lockDatabase(scm);") : NULL;
        const char *guard = lock ? strstr(lock, "if (wdm120) {") : NULL;
        const char *take = apply ? strstr(apply, "int held = wdm120Take(&r);") : NULL;
        const char *refuse = apply ? strstr(apply, "if (held != HC_MARK_MADE) {") : NULL;
        const char *open = apply ? strstr(apply, "RegOpenKey(HKEY_LOCAL_MACHINE, service, &keys.service)") : NULL;
        /* NDIS 5.1 first, then the wdm120 command's WDM 6.00 or 1.20 core. */
        const char *ndisRun = apply ? strstr(apply, "coreResult = HcNdis51(&ops, drivers, release, &why);") : NULL;
        const char *run = apply ? strstr(apply, "coreResult = keys.desc == &HcWdm600Desc ? HcWdm600(&ops, drivers, release, &why)") : NULL;
        const char *wdmRun = run;
        const char *close = run ? strstr(run, "stubHeldClose();") : NULL;
        const char *away = apply ? strstr(apply, "r = RegDeleteKey(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY);") : NULL;
        const char *unlock = apply ? strstr(apply, "unlockDatabase(lock);") : NULL;
        const char *service = apply ? strstr(apply, "ops.service = name;") : NULL;
        const char *copy = apply ? strstr(apply, "ops.copy = !copySupported ? NULL : keys.desc->strictCopy ? stubCopyNew : stubCopyPlain;") : NULL;
        const char *callback = strstr(text, "static int stubCopyMake(");
        const char *copyNew = callback ? strstr(callback, "CREATE_NEW") : NULL;
        const char *callbackEnd = callback ? strstr(callback, "\n}") : NULL;
        const char *remove = apply ? strstr(apply, "ops.remove = copySupported ? copyRemove : NULL;") : NULL;
        const char *taken = apply ? strstr(apply, "ops.taken = copySupported ? stubTaken : NULL;") : NULL;
        const char *identity = apply ? strstr(apply, "ops.identity = copySupported || settle ? stubIdentity : NULL;") : NULL;
        const char *stopped = apply ? strstr(apply, "ops.stopped = serviceStopped;") : NULL;
        const char *scan = strstr(text, "static int stubTaken(");
        const char *scanEnd = scan ? strstr(scan, "static int stubIdentity(") : NULL;
        const char *wdmValue = scan ? strstr(scan, "stubValueTaken(keys.parameters, HcWdm120Desc.copyValue, name)") : NULL;
        const char *ndisValue = scan ? strstr(scan, "stubValueTaken(keys.parameters, HcNdis51Desc.copyValue, name)") : NULL;
        CHECK(vista && call && vista < call);
        CHECK(version && laterRelease && only && call && version < laterRelease && laterRelease < only && only < call);
        CHECK(net && gateExit && takeNdis && ndisCall && dropNdis && endNdis &&
              gateExit < takeNdis && takeNdis < net && net < ndisCall && dropNdis < endNdis);
        CHECK(resolve && lock && guard && take && refuse && open &&
              resolve < lock && lock < guard && guard < take && take < refuse && refuse < open);
        CHECK(open && ndisRun && run && open < ndisRun && ndisRun < run);
        CHECK(close && away && unlock && run < close && close < away && away < unlock);
        CHECK(wdmRun && service && service < wdmRun && copy && copy < wdmRun && remove && remove < wdmRun);
        CHECK(wdmRun && taken && taken < wdmRun && identity && identity < wdmRun && stopped && stopped < wdmRun);
        CHECK(apply && callbackEnd && callbackEnd < apply && copyNew && copyNew < callbackEnd);
        CHECK(scanEnd && wdmValue && ndisValue && wdmValue < scanEnd && ndisValue < scanEnd);
    }
    {
        /* Case "scan lock failure": transact maps a lock failure other than
         * the timeout through HcNdis51LockExit (7 for scan); the header and
         * the usage list it. */
        const char *decl = strstr(text, "static int ndis51Transact(int argc, char **argv);");
        const char *entry = decl ? strstr(decl + 1, "static int ndis51Transact(") : NULL;
        const char *take = entry ? strstr(entry, "result = ndis51TransactionTake(&transaction, 0);") : NULL;
        const char *mapped = take ? strstr(take, "if (result) return HcNdis51LockExit(command, result);") : NULL;
        const char *run = entry ? strstr(entry, "HcNdis51TransactMachine(&ops, &machine,") : NULL;
        const char *usage = strstr(text, "static void ndis51Usage(void)");
        const char *usageEnd = usage ? strstr(usage, "\n}") : NULL;
        const char *usageScan = usage ? strstr(usage, "(scan) the lock failed other than by a timeout") : NULL;
        const char *header = strstr(text, "the lock failed other than by a timeout (scan).");
        int ok = take && mapped && run && mapped < run && usageScan && usageEnd && usageScan < usageEnd &&
                 header && usage && header < usage;
        if (!ok)
            printf("case \"scan lock failure\": transact does not map a lock failure through HcNdis51LockExit, "
                   "or the header or usage does not list it\n");
        CHECK(ok);
    }
    {
        /* Case "replacement between create and reopen": the copy is made
         * with CREATE_NEW and share none, fingerprinted through that handle,
         * which stays held for the commit or the rollback. */
        const char *copy = strstr(text, "static int stubCopyMake(");
        const char *end = copy ? strstr(copy, "\n}") : NULL;
        const char *create = copy ? strstr(copy, "CreateFile(to, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL)") : NULL;
        const char *held = create ? strstr(create, "stubHeldFile = file;") : NULL;
        const char *print = held ? strstr(held, "stubFingerprint(file, to, id, cap)") : NULL;
        const char *finger = strstr(text, "static int stubFingerprint(");
        const char *fingerEnd = finger ? strstr(finger, "\n}") : NULL;
        const char *index = finger ? strstr(finger, "info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow") : NULL;
        const char *links = finger ? strstr(finger, "info.nNumberOfLinks > 1") : NULL;
        int ok = end && create && held && print && print < end && !strstr(text, "CopyFile(from, to, TRUE)") &&
                 fingerEnd && index && links && index < fingerEnd && links < fingerEnd;
        if (!ok)
            printf("case \"replacement between create and reopen\": stubCopyNew does not create, hold and "
                   "fingerprint the copy through one handle, or the fingerprint lacks the file index or link count\n");
        CHECK(ok);
    }
    {
        /* Case "ownership token": the copy gets a new token in its stream
         * after it is filled and is fingerprinted again with it; the
         * fingerprint reads the token while the file is held; the token is
         * random from RtlGenRandom, resolved at run time; an identity read
         * for a removal holds the file also with a second link. */
        const char *copy = strstr(text, "static int stubCopyMake(");
        const char *end = copy ? strstr(copy, "\n}") : NULL;
        const char *plain = copy ? strstr(copy, "if (copied && !withToken) return") : NULL;
        const char *first = plain ? strstr(plain, "stubFingerprint(file, to, id, cap) == 1") : NULL;
        const char *made = first ? strstr(first, "stubTokenNew(id, token);") : NULL;
        const char *write = made ? strstr(made, "written = stubTokenWrite(to, token, &error);") : NULL;
        const char *again = write ? strstr(write, "stubFingerprint(file, to, id, cap) == 1") : NULL;
        const char *mine = again ? strstr(again, "int mine = HcStubTokenOutcome(written, hcIdentityTokenIs(id, token));") : NULL;
        const char *finger = strstr(text, "static int stubFingerprint(");
        const char *fingerEnd = finger ? strstr(finger, "\n}") : NULL;
        const char *read = finger ? strstr(finger, "if (stubTokenRead(path, token))") : NULL;
        const char *gen = strstr(text, "(GenRandom)GetProcAddress(advapi, \"SystemFunction036\")");
        const char *identity = strstr(text, "static int stubIdentity(");
        const char *identityEnd = identity ? strstr(identity, "\n}") : NULL;
        const char *hold = identity ? strstr(identity, "if (result > 0 && remove) {") : NULL;
        int ok = end && again && again < end && mine && mine < end && fingerEnd && read && read < fingerEnd && gen &&
                 strstr(text, "#define STUB_TOKEN_STREAM \":WKN51OWN\"") && identityEnd && hold && hold < identityEnd;
        if (!ok)
            printf("case \"ownership token\": the copy is not given a token before its read back, its read back "
                   "is not checked for that token, the fingerprint "
                   "does not read it, the token is not from RtlGenRandom, or a removal's identity is not held\n");
        CHECK(ok);
    }
    {
        /* Case "token stream beside the held copy": NTFS refuses a stream
         * open that does not share read, write and delete while the copy is
         * held with delete rights and no sharing, so both stream opens
         * share all three (the fakes cannot model sharing); a copy left
         * without a token says so. */
        const char *reader = strstr(text, "static int stubTokenRead(");
        const char *readerEnd = reader ? strstr(reader, "\n}") : NULL;
        const char *readOpen = reader ? strstr(reader, "CreateFile(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | "
                                                       "FILE_SHARE_DELETE, NULL,") : NULL;
        const char *writer = strstr(text, "static int stubTokenWrite(");
        const char *writerEnd = writer ? strstr(writer, "\n}") : NULL;
        const char *writeOpen = writer ? strstr(writer, "CreateFile(name, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | "
                                                        "FILE_SHARE_DELETE, NULL,") : NULL;
        const char *copy = strstr(text, "static int stubCopyMake(");
        const char *copyEnd = copy ? strstr(copy, "\n}") : NULL;
        const char *none = copy ? strstr(copy, "no ownership token, as the volume holds no streams") : NULL;
        const char *failed = copy ? strstr(copy, "the ownership token could not be written") : NULL;
        int ok = readerEnd && readOpen && readOpen < readerEnd && writerEnd && writeOpen && writeOpen < writerEnd &&
                 copyEnd && none && none < copyEnd && failed && failed < copyEnd;
        if (!ok)
            printf("case \"token stream beside the held copy\": a stream open does not share read, write and "
                   "delete, or a copy left without a token is not reported\n");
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
    gateSourceCases(text);
}

/* ------------------------------------------------------- adoption values */
typedef struct {
    HcValue values[HC_ADOPT_REPORT + 1];
    Image image;
    int hasDriver, hasStub, hasUsbd, writes, failAt, readFail;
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
    if (!strcmp(path, DRIVERS "\\USBD.SYS")) return a->hasUsbd;
    CHECK(!strcmp(path, a->stub));
    return a->hasStub;
}

static void value(HcValue *v, const char *text, unsigned long type)
{
    memset(v, 0, sizeof(*v));
    v->present = 1; v->type = type; v->size = (unsigned long)strlen(text) + 1;
    memcpy(v->data, text, v->size);
}

static HcAdoption adoptOps = {NULL, adoptRead, adoptWrite, adoptImports, adoptExists, NULL,
                             NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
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
    a->hasUsbd = (imports != 0);
    strcpy(a->expected, DRIVERS "\\vendor.sys");
    strcpy(a->stub, DRIVERS);
    strcat(a->stub, imports & 2 ? "\\WKN51K.SYS" : imports & 1 ? "\\WKN51U.SYS" : "\\WKN51.SYS");
    adoptOps.context = a;
}

static int sameValues(const HcValue *a, const HcValue *b, int count)
{
    int i;
    for (i = 0; i < count; ++i) {
        if (a[i].present != b[i].present) return 0;
        if (a[i].present && (a[i].type != b[i].type || a[i].size != b[i].size ||
            memcmp(a[i].largeData ? a[i].largeData : a[i].data,
                   b[i].largeData ? b[i].largeData : b[i].data, a[i].size))) return 0;
    }
    return 1;
}

static void reportValue(HcValue *v, unsigned long type)
{
    static const unsigned char binary[HC_VALUE_CAP + 1] = {0x34, 0, 0xfe};
    memset(v, 0, sizeof(*v));
    v->present = 1;
    v->type = type;
    if (type == 4) {
        v->size = 4;
        v->data[0] = 1;
    } else {
        v->size = sizeof(binary);
        v->largeData = binary;
    }
}

/* The NDIS 5.1 adoption with no private copy, as an earlier kit made it and
 * a release still takes it: the core's report override, release match and
 * refusal rules, which the copy does not change. */
static HcAdopt ndisPlainDesc;
static int ndisPlain(HcAdoption *ops, const char *drivers, int release, const char **why)
{
    ndisPlainDesc = HcNdis51Desc;
    ndisPlainDesc.copyValue = ndisPlainDesc.copyIdValue = NULL;
    return HcAdoptCore(ops, &ndisPlainDesc, drivers, release, why);
}

static void adoptionNoCopy(void)
{
    static const char *paths[] = {"vendor.sys", "System32\\Drivers\\vendor.sys", "\\SystemRoot\\System32\\Drivers\\vendor.sys"};
    Adoption a;
    HcValue original[HC_ADOPT_REPORT + 1], adopted[HC_ADOPT_REPORT + 1];
    const char *why;
    int imports, form, type, stage;
    for (imports = 0; imports < 4; ++imports) for (form = 0; form < 3; ++form) for (type = 1; type <= 2; ++type) {
        adoptionInit(&a, paths[form], imports, (unsigned long)type);
        memcpy(original, a.values, sizeof(original));
        CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 1);
        CHECK(a.values[0].type == 2 && !strcmp((char *)a.values[0].data,
              imports & 2 ? "System32\\Drivers\\WKN51K.SYS" :
              imports & 1 ? "System32\\Drivers\\WKN51U.SYS" : "System32\\Drivers\\WKN51.SYS"));
        CHECK(a.values[1].type == (unsigned long)type && a.values[1].size == original[0].size &&
              !memcmp(a.values[1].data, original[0].data, original[0].size));
        CHECK(a.values[2].type == 1 && !strcmp((char *)a.values[2].data, "vendor.sys"));
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0;
        CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0);
        CHECK(a.writes == 0 && sameValues(a.values, adopted, HC_ADOPT_REPORT + 1));
        CHECK(ndisPlain(&adoptOps, DRIVERS, 1, &why) == 1);
        CHECK(sameValues(a.values, original, HC_ADOPT_REPORT + 1));
        a.writes = 0;
        CHECK(ndisPlain(&adoptOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    }
    for (stage = 1; stage <= 4; ++stage) {
        adoptionInit(&a, paths[2], 1, 2);
        reportValue(&a.values[HC_ADOPT_REPORT], 3);
        memcpy(original, a.values, sizeof(original));
        a.failAt = stage;
        CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0);
        CHECK(sameValues(a.values, original, HC_ADOPT_REPORT + 1));
        a.failAt = a.writes = 0;
        CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 1);
        CHECK(!a.values[HC_ADOPT_REPORT].present);
        reportValue(&a.values[HC_ADOPT_REPORT], stage % 2 ? 4 : 3);
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0; a.failAt = stage;
        CHECK(ndisPlain(&adoptOps, DRIVERS, 1, &why) == 0);
        CHECK(sameValues(a.values, adopted, HC_ADOPT_REPORT + 1));
        a.failAt = a.writes = 0;
        CHECK(ndisPlain(&adoptOps, DRIVERS, 1, &why) == 1);
        original[HC_ADOPT_REPORT].present = 0;
        CHECK(sameValues(a.values, original, HC_ADOPT_REPORT + 1));
    }
    /* Refusals preserve every registry value and perform no writes. */
    for (imports = 2; imports < 4; ++imports) {
        adoptionInit(&a, paths[0], imports, 1);
        a.hasStub = 0;
        memcpy(original, a.values, sizeof(original));
        CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0);
        CHECK(a.writes == 0 && sameValues(a.values, original, HC_ADOPT_REPORT + 1));
    }
    adoptionInit(&a, "\\SystemRoot\\vendor.sys", 0, 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original, HC_ADOPT_REPORT + 1));
    CHECK(!strcmp(why, "ImagePath is not a supported driver path"));
    adoptionInit(&a, paths[0], 1, 2);
    value(&a.values[2], "previous.sys", 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original, HC_ADOPT_REPORT + 1));
    CHECK(!strcmp(why, "service is already adopted"));
    adoptionInit(&a, paths[0], 0, 1);
    put32(a.image.bytes + 0x98 + 108, 20);   /* only ndis.sys, no terminating descriptor */
    memcpy(original, a.values, sizeof(original));
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original, HC_ADOPT_REPORT + 1));
    CHECK(!strcmp(why, "driver image cannot be read as PE32"));
    adoptionInit(&a, paths[0], 1, 1);
    a.hasStub = 0;
    memcpy(original, a.values, sizeof(original));
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original, HC_ADOPT_REPORT + 1));
    a.hasStub = 1; a.hasDriver = 0;
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    a.hasDriver = 1; a.image.bytes[0] = 0;
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    a.readFail = 1;
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, "System32\\Drivers\\wkn51k.sys", 0, 1);
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, "System32\\Drivers\\wkn51u.sys", 0, 1);
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, "\\SystemRoot\\System32\\Drivers\\WKN51.SYS", 0, 1);
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, paths[0], 0, 1);
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 1);
    value(&a.values[0], "System32\\Drivers\\newvendor.sys", 2);
    a.writes = 0;
    memcpy(original, a.values, sizeof(original));
    CHECK(ndisPlain(&adoptOps, DRIVERS, 1, &why) == 0);
    CHECK(!strcmp(why, hcAdoptMismatch));
    CHECK(a.writes == 0 && sameValues(a.values, original, HC_ADOPT_REPORT + 1));
    value(&a.values[0], "System32\\Drivers\\WKN51.SYS", 2);
    value(&a.values[2], "different.sys", 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(ndisPlain(&adoptOps, DRIVERS, 1, &why) == 0);
    CHECK(!strcmp(why, hcAdoptMismatch));
    CHECK(a.writes == 0 && sameValues(a.values, original, HC_ADOPT_REPORT + 1));
    adoptionInit(&a, "Other\\vendor.sys", 0, 1);
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, paths[0], 0, 1);
    a.values[0].data[a.values[0].size - 1] = 'x';
    CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
}

/* --------------------------------------------------- WDM 1.20 adoption */
/* ---------------------------------------------------- NT stub adoption */
typedef struct {
    char paths[4][HC_PATH_CAP];
    const char *identities[4];        /* each file's content (its size and hashes) */
    unsigned long indexes[4];         /* each file's index on the volume */
    int links[4];                     /* each file's link count; 0 is one */
    /* Each file's ownership token, the stream the copy writes; 0 none. */
    unsigned long tokens[4];
    unsigned long made;               /* the file indexes given so far */
    int count;
} WdmFiles;

#define STUB_ID "4096-0badf00d-0000cafe"
#define VENDOR_ID "4096-00000000-00000001"
/* The identity of the first copy made in a fresh world (file index 1):
 * with its ownership token, and as a volume with no streams gives it. */
#define STUB_IX1 STUB_ID "-0000abcd-0000000000000001"
#define STUB_ID1 STUB_IX1 "-5eed000000000001"

typedef struct {
    /* ImagePath, saved, image, Start, other saved, other image, copy,
     * identity, and HC_ADOPT_REPORT the NDIS 5.1 report override. */
    HcValue values[HC_ADOPT_REPORT + 1];
    Image image, companion;
    int unreadableFile, routeBValues;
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
    /* NOSTREAMS: the volume holds no stream, so the copy's token write fails. */
    int noStreams;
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
 * its content, the volume serial number 0000abcd and its file index, then
 * the token its stream holds, if any (OUT 96 bytes). */
static const char *wdmFileId(const WdmFiles *files, int i, char *out)
{
    int n = snprintf(out, 96, "%s-0000abcd-%08lx%08lx", files->identities[i] ? files->identities[i] : "", 0UL,
                     files->indexes[i]);
    if (files->tokens[i] && n > 0 && n < 96)
        snprintf(out + n, (size_t)(96 - n), "-5eed0000%08lx", files->tokens[i]);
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
        files->tokens[i] = files->tokens[files->count];
    }
    files->tokens[files->count] = 0;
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
    /* The copy writes its token into its stream, which fails on a volume with no streams. */
    a->files->tokens[i] = a->noStreams ? 0 : a->createdIndex;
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
        a->files->tokens[j] = 0;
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
                           wdmCopy, wdmRemove, "example", wdmTaken, wdmIdentity, wdmStopped, NULL, NULL, NULL};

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

static int sameAdoptionValues(const HcValue *a, const HcValue *b, int count)
{
    int i;
    for (i = 0; i < count; ++i) {
        if (a[i].present != b[i].present) return 0;
        if (a[i].present && (a[i].type != b[i].type || a[i].size != b[i].size ||
            memcmp(a[i].data, b[i].data, a[i].size))) return 0;
    }
    return 1;
}

static HcAdoption ndisOps = {NULL, wdmAdoptRead, wdmAdoptWrite, wdmImports, wdmExists, NULL,
                            wdmCopy, wdmRemove, "example", wdmTaken, wdmIdentity, wdmStopped, NULL, NULL, NULL};

static void ndisInit(WdmAdopt *a, const char *path, int imports, unsigned long type)
{
    const char *modules[3] = {"ndis.sys"};
    unsigned count = 1;
    if (imports & 1) modules[count++] = "UsBd.SyS";
    if (imports & 2) modules[count++] = "WdFlDr.SyS";
    memset(a, 0, sizeof(*a));
    value(&a->values[0], path, type);
    build(&a->image, modules, count);
    a->hasDriver = a->hasStub = 1;
    a->hasUsbd = (imports != 0);
    strcpy(a->expected, DRIVERS "\\vendor.sys");
    strcpy(a->stub, imports & 2 ? DRIVERS "\\WKN51K.SYS" :
                    imports & 1 ? DRIVERS "\\WKN51U.SYS" : DRIVERS "\\WKN51.SYS");
    a->files = &a->localFiles;
    a->stopped = 1;
    ndisOps.context = a;
    ndisOps.service = "example";
}

static void adoption(void)
{
    static const char *paths[] = {"vendor.sys", "System32\\Drivers\\vendor.sys", "\\SystemRoot\\System32\\Drivers\\vendor.sys"};
    WdmAdopt a;
    HcValue original[8], adopted[8];
    const char *why;
    int imports, form, type, stage;
    for (imports = 0; imports < 4; ++imports) for (form = 0; form < 3; ++form) for (type = 1; type <= 2; ++type) {
        const char *copy = imports & 2 ? "WNK23EA1.SYS" : imports & 1 ? "WNU23EA1.SYS" : "WNN23EA1.SYS";
        char imagePath[HC_PATH_CAP], answer[HC_PATH_CAP + 80];
        ndisInit(&a, paths[form], imports, (unsigned long)type);
        memcpy(original, a.values, sizeof(original));
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
        snprintf(imagePath, sizeof(imagePath), "System32\\Drivers\\%s", copy);
        snprintf(answer, sizeof(answer), "adopted through %s (copy %s); original ImagePath saved",
                 hcPathLeaf(a.stub), copy);
        CHECK(!strcmp(why, answer));
        CHECK(a.values[0].type == 2 && !strcmp((char *)a.values[0].data, imagePath));
        CHECK(a.values[6].type == 1 && !strcmp((char *)a.values[6].data, copy));
        CHECK(a.values[7].type == 1 && !strcmp((char *)a.values[7].data, STUB_ID1));
        CHECK(a.copies == 1 && a.identities == 1 && a.files->count == 1);
        CHECK(a.writtenCount == 5 && a.written[0] == 1 && a.written[1] == 2 &&
              a.written[2] == 7 && a.written[3] == 6 && a.written[4] == 0);
        CHECK(a.values[1].type == (unsigned long)type && a.values[1].size == original[0].size &&
              !memcmp(a.values[1].data, original[0].data, original[0].size));
        CHECK(a.values[2].type == 1 && !strcmp((char *)a.values[2].data, "vendor.sys"));
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0;
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
        CHECK(a.writes == 0 && sameAdoptionValues(a.values, adopted, 8));
        CHECK(HcNdis51(&ndisOps, DRIVERS, 1, &why) == 1);
        CHECK(sameAdoptionValues(a.values, original, 8));
        CHECK(a.removes == 1 && a.files->count == 0 && !strcmp(hcPathLeaf(a.removed), copy));
        a.writes = 0;
        CHECK(HcNdis51(&ndisOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    }
    for (stage = 1; stage <= 5; ++stage) {
        ndisInit(&a, paths[2], 1, 2);
        memcpy(original, a.values, sizeof(original));
        a.failAt = stage;
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
        CHECK(sameAdoptionValues(a.values, original, 8));
        CHECK(a.copies == 1 && a.removes == 1 && a.files->count == 0);
        a.failAt = a.writes = 0;
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0; a.failAt = stage;
        CHECK(HcNdis51(&ndisOps, DRIVERS, 1, &why) == 0);
        CHECK(sameAdoptionValues(a.values, adopted, 8));
        CHECK(a.removes == 1 && a.files->count == 1);
    }
    /* Refusals preserve every registry value and perform no writes. */
    for (imports = 2; imports < 4; ++imports) {
        ndisInit(&a, paths[0], imports, 1);
        a.hasStub = 0;
        memcpy(original, a.values, sizeof(original));
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
        CHECK(a.writes == 0 && sameAdoptionValues(a.values, original, 8));
    }
    ndisInit(&a, "\\SystemRoot\\vendor.sys", 0, 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameAdoptionValues(a.values, original, 8));
    CHECK(!strcmp(why, "ImagePath is not a supported driver path"));
    ndisInit(&a, paths[0], 1, 2);
    value(&a.values[2], "previous.sys", 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameAdoptionValues(a.values, original, 8));
    CHECK(!strcmp(why, "service is already adopted"));
    ndisInit(&a, paths[0], 0, 1);
    put32(a.image.bytes + 0x98 + 108, 20);   /* only ndis.sys, no terminating descriptor */
    memcpy(original, a.values, sizeof(original));
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameAdoptionValues(a.values, original, 8));
    CHECK(!strcmp(why, "driver image cannot be read as PE32"));
    ndisInit(&a, paths[0], 1, 1);
    a.hasStub = 0;
    memcpy(original, a.values, sizeof(original));
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameAdoptionValues(a.values, original, 8));
    a.hasStub = 1; a.hasDriver = 0;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    a.hasDriver = 1; a.image.bytes[0] = 0;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    a.readFail = 1;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    ndisInit(&a, "System32\\Drivers\\wkn51k.sys", 0, 1);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    ndisInit(&a, "System32\\Drivers\\wkn51u.sys", 0, 1);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    ndisInit(&a, "\\SystemRoot\\System32\\Drivers\\WKN51.SYS", 0, 1);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    ndisInit(&a, "Other\\vendor.sys", 0, 1);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    ndisInit(&a, paths[0], 0, 1);
    a.values[0].data[a.values[0].size - 1] = 'x';
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
}

typedef struct {
    const char *service, *id;
    int disabled, disableError, enableError, disables, enables;
    int phantom, disabledOnError, identifyErrorAfterDisable;
} FakeNetDevice;

typedef struct {
    FakeNetDevice devices[4];
    FakeNetDevice *current;
    char record[512];
    size_t size;
    int writes, failWrite, enumerations, queries, stopAt;
    unsigned long ticks, elapsed;
} FakeNet;

static unsigned long fakeNetNext(void *context, unsigned long index, char *service, int *found)
{
    FakeNet *net = context;
    ++net->enumerations;
    *found = index < sizeof(net->devices) / sizeof(net->devices[0]);
    if (*found) {
        net->current = &net->devices[index];
        strcpy(service, net->current->service);
    }
    return 0;
}

static unsigned long fakeNetIdentify(void *context, char *id, int *disabled)
{
    FakeNet *net = context;
    if (net->current->disables && net->current->identifyErrorAfterDisable) return 5;
    *disabled = net->current->disabled;
    strcpy(id, net->current->id);
    return 0;
}

static int fakeNetHasId(FakeNet *net, const char *id)
{
    const char *entry;
    for (entry = net->record; *entry; entry += strlen(entry) + 1)
        if (!strcmp(entry, id)) return 1;
    return 0;
}

static unsigned long fakeNetDisable(void *context)
{
    FakeNet *net = context;
    FakeNetDevice *device = net->current;
    CHECK(fakeNetHasId(net, device->id));
    CHECK(!device->disabled);
    ++device->disables;
    if (device->disableError) {
        device->disabled = device->disabledOnError;
        return device->disableError;
    }
    device->disabled = 1;
    return 0;
}

static unsigned long fakeNetEnable(void *context, char *id, int *gone)
{
    FakeNet *net = context;
    unsigned i;
    CHECK(fakeNetHasId(net, id));
    *gone = 0;
    for (i = 0; i < sizeof(net->devices) / sizeof(net->devices[0]); ++i) {
        FakeNetDevice *device = &net->devices[i];
        if (!hcSame(device->id, id)) continue;
        if (device->phantom) return 0x0d;
        ++device->enables;
        if (device->enableError) return 23;
        device->disabled = 0;
        return 0;
    }
    *gone = 1;
    return 0x0d;
}

static unsigned long fakeNetRead(void *context, char **ids, size_t *size)
{
    FakeNet *net = context;
    if (!net->size) return 0;
    *ids = malloc(net->size);
    if (!*ids) return 8;
    memcpy(*ids, net->record, net->size);
    *size = net->size;
    return 0;
}

static unsigned long fakeNetWrite(void *context, const char *ids, size_t size)
{
    FakeNet *net = context;
    ++net->writes;
    if (net->failWrite == net->writes || size > sizeof(net->record)) return 5;
    memset(net->record, 0, sizeof(net->record));
    if (size) memcpy(net->record, ids, size);
    net->size = size;
    return 0;
}

static int fakeNetCompare(const char *a, const char *b)
{
    return !hcSame(a, b);
}

static int fakeNetStopped(void *context, const char *name)
{
    FakeNet *net = context;
    CHECK(!strcmp(name, "Ether"));
    ++net->queries;
    if (net->stopAt < 0) return -1;
    return net->stopAt && net->queries >= net->stopAt;
}

static unsigned long fakeNetTicks(void *context)
{
    FakeNet *net = context;
    return (net->ticks + net->elapsed) & 0xffffffffUL;
}

static void fakeNetSleep(void *context, unsigned long delay)
{
    FakeNet *net = context;
    net->elapsed += delay;
}

static void ndis51DevicesCases(void)
{
    static const FakeNet initial = {
        .devices = { { .service = "ETHer", .id = "PCI\\A" },
                     { .service = "Ether", .id = "PCI\\B", .disabled = 1 },
                     { .service = "other", .id = "PCI\\C" },
                     { .service = "ether", .id = "PCI\\D" } },
        .stopAt = 3
    };
    FakeNet net = initial;
    HcNdis51DeviceOps ops = { &net, fakeNetNext, fakeNetIdentify, fakeNetDisable, fakeNetEnable,
                            fakeNetRead, fakeNetWrite, fakeNetCompare, fakeNetStopped,
                            fakeNetTicks, fakeNetSleep };
    static const char both[] = "PCI\\A\0PCI\\D\0";
    static const char first[] = "PCI\\A\0";
    static const char last[] = "PCI\\D\0";
    char longId[HC_NDIS51_ID_CAP + 1];

    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 0);
    CHECK(net.writes == 2 && net.size == sizeof(both) && !memcmp(net.record, both, sizeof(both)));
    CHECK(net.devices[0].disabled && net.devices[3].disabled);
    CHECK(net.devices[1].disabled && !net.devices[1].disables && !net.devices[2].disabled);
    CHECK(net.queries == 3 && net.elapsed == 500);
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 0 && !net.size && net.writes == 3);
    CHECK(!net.devices[0].disabled && !net.devices[3].disabled);
    CHECK(net.devices[1].disabled && !net.devices[1].enables && !net.devices[2].enables);
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 0 && net.writes == 3);

    /* An unresolved entry blocks enumeration and preserves the pending list. */
    net = initial;
    net.devices[0].disabled = net.devices[3].disabled = 1;
    net.devices[3].phantom = 1;
    memcpy(net.record, both, sizeof(both));
    net.size = sizeof(both);
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1);
    CHECK(!net.enumerations && !net.writes && !net.queries);
    CHECK(!net.devices[0].disabled && net.devices[3].disabled);
    CHECK(net.size == sizeof(both) && !memcmp(net.record, both, sizeof(both)));
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 1);
    CHECK(net.size == sizeof(last) && !memcmp(net.record, last, sizeof(last)));
    net.devices[3].phantom = 0;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 0);
    CHECK(net.devices[3].enables == 1 && net.devices[3].disables == 1);
    CHECK(net.size == sizeof(both) && !memcmp(net.record, both, sizeof(both)));

    net = initial;
    memcpy(net.record, first, sizeof(first));
    net.size = sizeof(first);
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 0);
    CHECK(!net.size && net.devices[0].enables == 1 && !net.devices[0].disabled);

    net = initial;
    net.devices[0].disabled = 1;
    memcpy(net.record, first, sizeof(first));
    net.size = sizeof(first);
    net.failWrite = 1;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1);
    CHECK(!net.enumerations && !net.devices[0].disabled && !net.devices[0].disables);
    CHECK(net.size == sizeof(first) && !memcmp(net.record, first, sizeof(first)));
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 0 && !net.size);

    net = initial;
    net.devices[3].disableError = 0x17;
    net.devices[3].identifyErrorAfterDisable = 1;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1);
    CHECK(net.size == sizeof(first) && !memcmp(net.record, first, sizeof(first)));
    CHECK(net.devices[0].disabled && !net.devices[3].disabled && !net.queries);
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 0 && !net.size);
    CHECK(net.devices[0].enables == 1 && !net.devices[3].enables);
    CHECK(!net.devices[0].disabled && net.devices[1].disabled);

    net = initial;
    net.devices[3].disableError = 0x17;
    net.failWrite = 3;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1 && net.writes == 3);
    CHECK(net.size == sizeof(both) && !memcmp(net.record, both, sizeof(both)));

    net = initial;
    net.devices[3].disableError = 5;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1);
    CHECK(net.size == sizeof(first) && !memcmp(net.record, first, sizeof(first)));

    net = initial;
    net.devices[3].disableError = 5;
    net.devices[3].disabledOnError = 1;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1 && net.devices[3].disabled);
    CHECK(net.size == sizeof(both) && !memcmp(net.record, both, sizeof(both)));

    net = initial;
    net.devices[3].disableError = 5;
    net.devices[3].identifyErrorAfterDisable = 1;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1);
    CHECK(net.size == sizeof(both) && !memcmp(net.record, both, sizeof(both)));

    net = initial;
    memset(longId, 'A', sizeof(longId) - 1);
    longId[sizeof(longId) - 1] = 0;
    net.devices[0].id = longId;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1);
    CHECK(!net.writes && !net.size && !net.devices[0].disables);
    longId[HC_NDIS51_ID_CAP - 1] = 0;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 0);
    CHECK(net.devices[0].disables == 1 && fakeNetHasId(&net, longId));
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 0 && !net.size);

    net = initial;
    net.failWrite = 2;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1);
    CHECK(net.devices[0].disabled && !net.devices[3].disables);
    CHECK(fakeNetHasId(&net, "PCI\\A") && !fakeNetHasId(&net, "PCI\\D"));

    net = initial;
    net.stopAt = 0;
    net.ticks = 0xffffffffUL - 100;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 3);
    CHECK(net.elapsed == 15000 && net.queries == 61 && net.size == sizeof(both));

    net = initial;
    net.stopAt = -1;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 1);
    CHECK(net.queries == 1 && !net.elapsed && net.size == sizeof(both));

    net = initial;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 0);
    net.devices[3].enableError = 1;
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 1);
    CHECK(net.size == sizeof(last) && !memcmp(net.record, last, sizeof(last)));
    CHECK(!net.devices[0].disabled && net.devices[3].disabled);
    net.devices[3].enableError = 0;
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 0 && !net.size);
    CHECK(net.devices[0].enables == 1 && net.devices[3].enables == 2);

    net = initial;
    CHECK(HcNdis51Devices(&ops, "Ether", 0) == 0);
    net.devices[0].id = "PCI\\replacement";
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 0 && !net.size);
    CHECK(!net.devices[0].enables && net.devices[3].enables == 1 && !net.devices[3].disabled);

    net = initial;
    CHECK(HcNdis51Devices(&ops, "missing", 0) == 0);
    CHECK(!net.writes && !net.size && !net.queries && !net.devices[0].disables);

    net = initial;
    memcpy(net.record, both, sizeof(both) - 1);
    net.size = sizeof(both) - 1;
    CHECK(HcNdis51Devices(&ops, "Ether", 1) == 1);
    CHECK(!net.writes && !net.devices[0].enables && !net.devices[3].enables);

    /* A transaction's disable keeps what an earlier run left disabled down,
     * adds the rest, and its single enable restores them all. */
    net = initial;
    net.devices[0].disabled = 1;
    memcpy(net.record, first, sizeof(first));
    net.size = sizeof(first);
    CHECK(HcNdis51DevicesKeep(&ops, "Ether", 0, 1) == 0);
    CHECK(!net.devices[0].enables && net.devices[0].disabled && net.devices[3].disabled);
    CHECK(net.size == sizeof(both) && !memcmp(net.record, both, sizeof(both)));
    CHECK(HcNdis51DevicesKeep(&ops, "Ether", 1, 0) == 0 && !net.size);
    CHECK(!net.devices[0].disabled && !net.devices[3].disabled);
}

static void ndis51StubCopies(void)
{
    static const char *badRecords[] = {"WNN23EA2.SYS", "WNN23EG1.SYS", "WKL23EA1.SYS"};
    static const char *alreadyAdopted[] = {
        "System32\\Drivers\\WKW120L.SYS", "System32\\Drivers\\WKW120U.SYS",
        "System32\\Drivers\\WKW120A.SYS", "\\SystemRoot\\System32\\Drivers\\wkl23ea1.sys"
    };
    WdmAdopt a, b;
    HcAdoption noFiles;
    HcValue original[8];
    const char *why;
    unsigned i;

    ndisInit(&a, "vendor.sys", 0, 1);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
    ndisInit(&b, "vendor.sys", 0, 1);
    b.files = a.files;
    ndisOps.service = "second";
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
    CHECK(!strcmp((char *)a.values[0].data, "System32\\Drivers\\WNN23EA1.SYS"));
    CHECK(!strcmp((char *)b.values[0].data, "System32\\Drivers\\WNN8D4DD.SYS"));
    CHECK(a.files->count == 2);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 1, &why) == 1);
    CHECK(b.removes == 1 && !strcmp(b.removed, DRIVERS "\\WNN8D4DD.SYS") &&
          a.files->count == 1 && wdmFileIndex(a.files, DRIVERS "\\WNN23EA1.SYS") == 0);

    ndisInit(&a, "vendor.sys", 0, 1);
    ndisOps.service = "EXAMPLE";
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
    CHECK(!strcmp((char *)a.values[6].data, "WNN23EA1.SYS"));

    ndisInit(&a, "vendor.sys", 0, 1);
    strcpy(a.files->paths[a.files->count++], DRIVERS "\\wnn23ea1.sys");
    a.files->identities[0] = VENDOR_ID;
    a.takenNames[0] = "wnn23ea2.sys";
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
    CHECK(a.probes == 3 && a.takenChecks == 2 && !strcmp((char *)a.values[6].data, "WNN23EA3.SYS"));

    ndisInit(&a, "vendor.sys", 1, 2);
    a.copyFail = 1;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
    CHECK(!a.writes && a.copies == 1 && !a.identities && !a.files->count);
    a.copyFail = 0;
    a.identityFail = 1;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
    CHECK(!a.writes && a.identities == 1 && a.removes == 1 && a.files->count == 1);
    CHECK(strstr(why, "WNU23EA1.SYS could not be deleted") != NULL);

    ndisInit(&a, "vendor.sys", 1, 2);
    a.failAt = 5;
    a.failAt2 = 6;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == -1);
    CHECK(!a.removes && a.files->count == 1 && strstr(why, "WNU23EA1.SYS was left"));

    ndisInit(&a, "vendor.sys", 0, 1);
    a.stopped = 0;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && !a.writes && !a.copies);
    CHECK(!strcmp(why, "service is running or starting; stop it first"));
    a.stopped = 1;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
    a.writes = a.identities = a.stopped = 0;
    CHECK(HcNdis51(&ndisOps, DRIVERS, 1, &why) == 0 && !a.writes && !a.removes && !a.identities);
    CHECK(!strcmp(why, "service is running or starting; stop it first"));
    a.stopped = 1;
    noFiles = ndisOps;
    noFiles.identity = NULL;
    CHECK(HcNdis51(&noFiles, DRIVERS, 1, &why) == 0 && !a.writes && !a.removes && !a.identities);
    CHECK(!strcmp(why, "the stub copy of this service is managed on Windows 2000 only; nothing changed"));
    noFiles.identity = ndisOps.identity;
    noFiles.remove = NULL;
    CHECK(HcNdis51(&noFiles, DRIVERS, 1, &why) == 0 && !a.writes && !a.removes && !a.identities);
    CHECK(!strcmp(why, "the stub copy of this service is managed on Windows 2000 only; nothing changed"));
    noFiles.copy = NULL; noFiles.taken = NULL; noFiles.identity = NULL;
    for (i = 0; i < sizeof(badRecords) / sizeof(badRecords[0]); ++i) {
        value(&a.values[6], badRecords[i], 1);
        CHECK(HcNdis51(&ndisOps, DRIVERS, 1, &why) == 0 && !a.writes && !a.removes && !a.identities);
        CHECK(!strcmp(why, "recorded stub copy does not match ImagePath"));
    }
    value(&a.values[0], "System32\\Drivers\\WKL23EA1.SYS", 2);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 1, &why) == 0 && !a.writes && !a.removes && !a.identities);

    ndisInit(&a, "vendor.sys", 0, 1);
    memcpy(original, a.values, sizeof(original));
    a.values[1] = a.values[0];
    value(&a.values[0], "System32\\Drivers\\WKN51.SYS", 2);
    value(&a.values[2], "vendor.sys", 1);
    noFiles.context = &a;
    CHECK(HcNdis51(&noFiles, DRIVERS, 1, &why) == 1);
    CHECK(sameAdoptionValues(a.values, original, 8) && !a.identities && !a.removes);

    for (i = 0; i < sizeof(alreadyAdopted) / sizeof(alreadyAdopted[0]); ++i) {
        ndisInit(&a, alreadyAdopted[i], 0, 1);
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && !a.writes && !a.copies);
        CHECK(!strcmp(why, "service is already adopted"));
    }
    for (i = 4; i <= 6; ++i) {
        ndisInit(&a, "vendor.sys", 0, 1);
        value(&a.values[i], "vendor.sys", 1);
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0 && !a.writes && !a.copies);
        CHECK(!strcmp(why, "service is already adopted"));
    }
    wdmInit(&a, "System32\\Drivers\\WNU23EA1.SYS", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && !a.writes && !a.copies);
    CHECK(!strcmp(why, "service is already adopted"));
}

static int netExists(void *context, const char *path)
{
    WdmAdopt *a = (WdmAdopt *)context;
    if (!strcmp(path, "SYSTEM\\vendor.sys")) return a->hasDriver;
    if (!strcmp(path, "SYSTEM\\vendor.sys.W51.SYS")) return a->hasSupplement;
    CHECK(!strcmp(path, "SYSTEM\\WK510007.SYS"));
    return a->hasStub;
}

enum { COMPANION_OPT = 0x58, COMPANION_RAW = 0x200, COMPANION_RVA = 0x1000, COMPANION_START = 20 };

/* wkn51probe.py and mkdetect.py's single-section layout without native
 * imports. The legacy form has no payload or named exports. */
static void buildCompanion(Image *out, const Image *vendor, int legacy)
{
    unsigned char *file = out->bytes, *s = file + COMPANION_RAW;
    unsigned char *opt = file + COMPANION_OPT, *section = opt + 224;
    unsigned long end = COMPANION_START + (legacy ? 0 : vendor->size);
    unsigned long dir = legacy ? COMPANION_START : (end + 4) & ~3UL;
    unsigned long functions = dir + 40, names = functions + 8, ordinals = names + 8;
    unsigned long endName = ordinals + 4, startName = endName + sizeof("WkN51ImageEnd");
    unsigned long module = legacy ? functions : startName + sizeof("WkN51ImageStart");
    unsigned long virtualSize = module + sizeof("vendor.sys.W51.SYS");
    unsigned long rawSize = (virtualSize + COMPANION_RAW - 1) & ~(COMPANION_RAW - 1UL);

    memset(out, 0, sizeof(*out));
    CHECK(COMPANION_RAW + rawSize <= sizeof(out->bytes));
    file[0] = 'M'; file[1] = 'Z';
    put32(file + 0x3c, 0x40);
    memcpy(file + 0x40, "PE\0\0", 4);
    put16(file + 0x44, 0x14c);
    put16(file + 0x46, 1);
    put16(file + 0x54, 224);
    put16(file + 0x56, 0x2102);
    put16(opt, 0x10b);
    put32(opt + 8, rawSize);
    put32(opt + 28, 0x10000);
    put32(opt + 32, COMPANION_RVA);
    put32(opt + 36, COMPANION_RAW);
    put16(opt + 40, 3);
    put16(opt + 42, 10);
    put16(opt + 48, 3);
    put16(opt + 50, 10);
    put32(opt + 56, COMPANION_RVA + ((virtualSize + COMPANION_RVA - 1) & ~(COMPANION_RVA - 1UL)));
    put32(opt + 60, COMPANION_RAW);
    put16(opt + 68, 1);
    put32(opt + 72, 0x100000);
    put32(opt + 76, 0x1000);
    put32(opt + 80, 0x100000);
    put32(opt + 84, 0x1000);
    put32(opt + 92, 16);
    put32(opt + 96, COMPANION_RVA + dir);
    put32(opt + 100, virtualSize - dir);
    put32(opt + 104, COMPANION_RVA);
    put32(opt + 108, COMPANION_START);
    memcpy(section, ".idata", 6);
    put32(section + 8, virtualSize);
    put32(section + 12, COMPANION_RVA);
    put32(section + 16, rawSize);
    put32(section + 20, COMPANION_RAW);
    put32(section + 36, 0xc0000040UL);
    put32(s + dir + 12, COMPANION_RVA + module);
    put32(s + dir + 16, 1);
    put32(s + dir + 28, COMPANION_RVA + functions);
    put32(s + dir + 32, COMPANION_RVA + (legacy ? functions : names));
    put32(s + dir + 36, COMPANION_RVA + (legacy ? functions : ordinals));
    memcpy(s + module, "vendor.sys.W51.SYS", sizeof("vendor.sys.W51.SYS"));
    if (!legacy) {
        memcpy(s + COMPANION_START, vendor->bytes, vendor->size);
        put32(s + dir + 20, 2);
        put32(s + dir + 24, 2);
        put32(s + functions, COMPANION_RVA + end);
        put32(s + functions + 4, COMPANION_RVA + COMPANION_START);
        put32(s + names, COMPANION_RVA + endName);
        put32(s + names + 4, COMPANION_RVA + startName);
        put16(s + ordinals + 2, 1);
        memcpy(s + endName, "WkN51ImageEnd", sizeof("WkN51ImageEnd"));
        memcpy(s + startName, "WkN51ImageStart", sizeof("WkN51ImageStart"));
    }
    out->size = COMPANION_RAW + rawSize;
}

static void companionBounds(void)
{
    const unsigned long limit = 0x1000000UL, rva = 2 * COMPANION_RVA;
    const unsigned long raw = 8 * COMPANION_RAW, rawSize = limit + COMPANION_RAW;
    unsigned char *file = (unsigned char *)calloc(1, raw + rawSize);
    unsigned char *vendor = (unsigned char *)calloc(1, limit + 1);
    Image smallVendor, template;
    unsigned char *section, *functions;

    CHECK(file && vendor);
    if (!file || !vendor) {
        free(file);
        free(vendor);
        return;
    }
    build(&smallVendor, NULL, 0);
    memcpy(vendor, smallVendor.bytes, smallVendor.size);
    buildCompanion(&template, &smallVendor, 0);
    /* Use a separate section for the payload so the exports still resolve
     * when its End moves outside the payload's loaded section. */
    CHECK(template.size <= raw);
    memcpy(file, template.bytes, template.size);
    memcpy(file + raw, vendor, limit + 1);
    section = file + COMPANION_OPT + 224 + 40;
    functions = file + COMPANION_RAW + hcU32(file + COMPANION_OPT + 96) - COMPANION_RVA + 40;
    put16(file + 0x46, 2);
    put32(file + COMPANION_OPT + 56, rva + limit + COMPANION_RVA);
    put32(section + 8, limit + 2);
    put32(section + 12, rva);
    put32(section + 16, rawSize);
    put32(section + 20, raw);
    put32(section + 36, 0xc0000040UL);
    put32(functions + 4, rva);
    put32(functions, rva + limit);
    CHECK(HcCompanionMatches(vendor, limit, file, raw + rawSize) == HC_COMPANION_MATCH);
    put32(functions, rva + limit + 1);
    CHECK(HcCompanionMatches(vendor, limit + 1, file, raw + rawSize) == HC_COMPANION_INVALID);
    put32(functions, rva + limit);
    put32(section + 8, limit);
    CHECK(HcCompanionMatches(vendor, limit, file, raw + rawSize) == HC_COMPANION_INVALID);
    put32(section + 8, limit - 1);
    CHECK(HcCompanionMatches(vendor, limit, file, raw + rawSize) == HC_COMPANION_INVALID);
    put32(section + 8, limit + 2);
    put32(section + 16, limit - COMPANION_RAW);
    CHECK(HcCompanionMatches(vendor, limit, file, raw + rawSize) == HC_COMPANION_INVALID);
    put32(section + 16, rawSize);
    vendor[0] = file[raw] = 'X';
    CHECK(HcCompanionMatches(vendor, limit, file, raw + rawSize) == HC_COMPANION_INVALID);
    free(file);
    free(vendor);
}

static unsigned char *netReadFile(void *context, const char *path, unsigned long *size)
{
    WdmAdopt *a = (WdmAdopt *)context;
    int driver = !strcmp(path, "SYSTEM\\vendor.sys");
    const Image *image = driver ? &a->image : &a->companion;
    unsigned char *data;
    CHECK(driver || !strcmp(path, "SYSTEM\\vendor.sys.W51.SYS"));
    if (a->unreadableFile == (driver ? 1 : 2)) return NULL;
    data = malloc(image->size);
    if (data) {
        *size = image->size;
        memcpy(data, image->bytes, *size);
    }
    return data;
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

static int netRouteBValues(void *context)
{
    return ((WdmAdopt *)context)->routeBValues;
}

static void netRouteBRefusals(const HcAdoption *ops, WdmAdopt *a)
{
    static const char *const privateDrivers[] = {"wK6r0008.sys", "WK510008.SYS", "WKN6R.SYS"};
    HcValue driver = a->values[HC_NET_DRIVER];
    const char *why;
    unsigned i;
    a->routeBValues = 1;
    CHECK(!HcNdis51Net(ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why));
    CHECK(!strcmp(why, "Net instance has a route B adoption") && !a->writes);
    a->routeBValues = -1;
    CHECK(!HcNdis51Net(ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why));
    CHECK(why && !strcmp(why, "cannot read the route B adoption values") && !a->writes);
    a->routeBValues = 0;
    for (i = 0; i < sizeof(privateDrivers) / sizeof(privateDrivers[0]); ++i) {
        value(&a->values[HC_NET_DRIVER], privateDrivers[i], 1);
        CHECK(!HcNdis51Net(ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why));
        CHECK(!strcmp(why, "Net instance has a route B adoption") && !a->writes);
    }
    a->values[HC_NET_DRIVER] = driver;
}

static void netCompanionRefusals(HcAdoption *ops, WdmAdopt *a)
{
    static const char mismatch[] = "companion does not match the installed driver image: regenerate it "
                                   "with wkn51probe.py and copy it beside the driver";
    const char *reason[] = {
        "companion has no driver image extent: regenerate it with wkn51probe.py",
        mismatch, mismatch, mismatch, mismatch, mismatch, mismatch, mismatch, mismatch,
        "cannot read the installed driver image (64 MiB file limit)",
        "cannot read the companion (64 MiB file limit)"
    };
    HcValue before[HC_NET_VALUES];
    const char *why;
    unsigned i;
    memcpy(before, a->values, sizeof(before));
    for (i = 0; i < sizeof(reason) / sizeof(reason[0]); ++i) {
        unsigned char *file = a->companion.bytes;
        unsigned long dir;
        buildCompanion(&a->companion, &a->image, i == 0);
        dir = COMPANION_RAW + hcU32(file + COMPANION_OPT + 96) - COMPANION_RVA;
        switch (i) {
        case 1: file[COMPANION_RAW + COMPANION_START + 1] ^= 1; break;
        case 2: a->companion.size = COMPANION_RAW + COMPANION_START + a->image.size - 1; break;
        case 3: put32(file + COMPANION_OPT + 96, COMPANION_RVA - 1); break;
        case 4: a->companion.size = COMPANION_OPT + 100; break;
        case 5: put32(file + dir + 40, COMPANION_RVA + COMPANION_START); break; /* empty */
        case 6: put32(file + dir + 40, COMPANION_RVA + dir - COMPANION_RAW); break; /* forwarder */
        case 7: {
            /* A full-length extent beginning near the end of the section runs out of bytes. */
            unsigned long rawSize = a->companion.size - COMPANION_RAW;
            unsigned long start = COMPANION_RVA + rawSize - 1;
            put32(file + COMPANION_OPT + 224 + 8, rawSize);
            put32(file + dir + 40, start + a->image.size);
            put32(file + dir + 44, start);
            break;
        }
        case 8: put32(file + dir + 48, COMPANION_RVA - 1); break; /* name RVA */
        case 9: a->unreadableFile = 1; break;
        case 10: a->unreadableFile = 2; break;
        }
        CHECK(!HcNdis51Net(ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why));
        CHECK(!strcmp(why, reason[i]));
        CHECK(!a->writes && sameValues(a->values, before, HC_NET_VALUES));
    }
    a->unreadableFile = 0;
}

static void netAdoption(void)
{
    char otherDrive[16];
    HcAdoption ops = {NULL, wdmAdoptRead, wdmAdoptWrite, NULL, netExists, NULL,
                      NULL, NULL, NULL, NULL, NULL, NULL, NULL, netReadFile, NULL};
    WdmAdopt a;
    HcValue original[HC_NET_VALUES], adopted[HC_NET_VALUES];
    const char *why;
    int i, hasVxds;

    /* The drive letter is assembled here, so that no line holds a drive path. */
    snprintf(otherDrive, sizeof(otherDrive), "%c:%s", 'A' + 3, "\\OTHER.SYS");
    ops.context = &a;
    for (hasVxds = 0; hasVxds <= 1; ++hasVxds) {
        memset(&a, 0, sizeof(a));
        a.hasDriver = a.hasStub = a.hasSupplement = 1;
        value(&a.values[HC_NET_DRIVER], "vendor.sys", 1);
        if (hasVxds) value(&a.values[HC_NET_VXDS], "VENDOR.SYS", 1);
        reportValue(&a.values[HC_NET_REPORT], hasVxds ? 4 : 3);
        build(&a.image, NULL, 0);
        buildCompanion(&a.companion, &a.image, 0);
        memcpy(original, a.values, sizeof(original));
        netAliasName = "VENDOR~1.SYS";
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "000x", 0, &why));
        a.hasSupplement = 0;
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why) && !a.writes);
        a.hasSupplement = 1;
        netAliasName = otherDrive;
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why) && !a.writes);
        CHECK(!strcmp(why, "cannot form a DOS name for the companion"));
        netAliasName = "vendor.sys.W51.SYS";
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why) && !a.writes);
        CHECK(!strcmp(why, "cannot form a DOS name for the companion"));
        netAliasName = "VENDOR~1.SYS";
        value(&a.values[HC_NET_COMPANION], "OLD~1.SYS", 1);
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why) && !a.writes);
        CHECK(!strcmp((char *)a.values[HC_NET_COMPANION].data, "OLD~1.SYS"));
        a.values[HC_NET_COMPANION].present = 0;
        a.hasStub = 0;
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why) && !a.writes);
        CHECK(!strcmp(why, "original image, companion or private stub missing from SYSTEM"));
        a.hasStub = 1;
        netAliasName = "VENDOR~1.SYS";
        value(&a.values[HC_NET_VXDS], "other.vxd,vendor.sys", 1);
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why) && !a.writes);
        memcpy(a.values, original, sizeof(original));
        netRouteBRefusals(&ops, &a);
        netCompanionRefusals(&ops, &a);
        for (i = 1; i <= HC_NET_VALUES; ++i) {
            a.writes = 0; a.failAt = i;
            CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why));
            CHECK(sameValues(a.values, original, HC_NET_VALUES));
        }
        a.failAt = 0;
        CHECK(HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why) == 1);
        CHECK(!a.values[HC_NET_REPORT].present);
        CHECK(!strcmp((char *)a.values[HC_NET_DRIVER].data, "WK510007.SYS"));
        CHECK(!strcmp((char *)a.values[HC_NET_VXDS].data, "WK510007.SYS"));
        CHECK(!strcmp((char *)a.values[HC_NET_IMAGE].data, "vendor.sys"));
        CHECK(a.values[HC_NET_COMPANION].present && a.values[HC_NET_COMPANION].type == 1 &&
              !strcmp((char *)a.values[HC_NET_COMPANION].data, "VENDOR~1.SYS"));
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 0, &why));
        reportValue(&a.values[HC_NET_REPORT], hasVxds ? 3 : 4);
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0;
        a.routeBValues = 1;
        CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 1, &why));
        CHECK(!strcmp(why, "Net instance has a route B adoption") && !a.writes);
        CHECK(sameValues(a.values, adopted, HC_NET_VALUES));
        a.routeBValues = 0;
        for (i = 1; i <= HC_NET_VALUES; ++i) {
            a.writes = 0; a.failAt = i;
            CHECK(!HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 1, &why));
            CHECK(sameValues(a.values, adopted, HC_NET_VALUES));
        }
        a.failAt = 0;
        CHECK(HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 1, &why) == 1);
        original[HC_NET_REPORT].present = 0;
        CHECK(sameValues(a.values, original, HC_NET_VALUES));
        memcpy(a.values, adopted, sizeof(adopted));
        a.values[HC_NET_COMPANION].present = 0;
        a.values[HC_NET_REPORT].present = 0;
        CHECK(HcNdis51Net(&ops, netAlias, netRouteBValues, "SYSTEM", "0007", 1, &why) == 1);
        CHECK(sameValues(a.values, original, HC_NET_VALUES));
    }
}

static void adoptionNeedsUsbd(void)
{
    static const char *cameraModules[] = {"ntoskrnl.exe", "KS.SYS", "USBD.SYS"};
    Adoption ndis;
    WdmAdopt wdm;
    HcValue ndisOriginal[HC_ADOPT_REPORT + 1], wdmOriginal[8];
    const char *why;
    int variant;

    for (variant = 0; variant < 3; ++variant) {
        adoptionInit(&ndis, "vendor.sys", variant, 1);
        ndis.hasUsbd = 0;
        if (variant) {
            CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && ndis.writes == 0);
            CHECK(HcAdoptExitCode(0, why) == 3);
            memcpy(ndisOriginal, ndis.values, sizeof(ndisOriginal));
            ndis.hasUsbd = -1;
            CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 0 && ndis.writes == 0);
            CHECK(HcAdoptExitCode(0, why) == 1);
            CHECK(!strcmp(why, "cannot check for USBD.SYS in System32\\Drivers"));
            CHECK(sameValues(ndis.values, ndisOriginal, HC_ADOPT_REPORT + 1));
            ndis.hasUsbd = 1;
        }
        CHECK(ndisPlain(&adoptOps, DRIVERS, 0, &why) == 1);
        CHECK(HcAdoptExitCode(1, why) == 0);
        CHECK(!strcmp((char *)ndis.values[0].data + strlen("System32\\Drivers"),
                      ndis.stub + strlen(DRIVERS)));
        ndis.hasUsbd = 0;
        CHECK(ndisPlain(&adoptOps, DRIVERS, 1, &why) == 1);
    }
    /* With a private copy: judged on the chosen stub before any copy is
     * made, so an exit-3 adoption makes, journals and writes nothing. */
    for (variant = 1; variant < 3; ++variant) {
        WdmAdopt copy;
        ndisInit(&copy, "vendor.sys", variant, 1);
        copy.hasUsbd = 0;
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 0);
        CHECK(HcAdoptExitCode(0, why) == 3 && HcAdoptApplyResult(0, why) == 3);
        CHECK(!copy.copies && !copy.writes && !copy.files->count && !copy.probes);
        copy.hasUsbd = 1;
        CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1 && copy.copies == 1);
    }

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

    adoptionInit(&ndis, "Other\\vendor.sys", 0, 1);
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && ndis.writes == 0);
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

static void stubCopyRelease(int ndis)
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
    const char *copy = ndis ? "WNN23EA1.SYS" : "WKL23EA1.SYS";
    HcAdoption *fileOps = ndis ? &ndisOps : &wdmOps;
    int (*apply)(const HcAdoption *, const char *, int, const char **) = ndis ? HcNdis51 : HcWdm120;
    char path[HC_PATH_CAP], answer[160];
    int i;
    snprintf(path, sizeof(path), "%s\\%s", DRIVERS, copy);
    for (i = GONE; i <= ID_UNREAD; ++i) {
        int left = i != GONE && i != MATCH;
        if (ndis) ndisInit(&a, "vendor.sys", 0, 1);
        else wdmInit(&a, "vendor.sys", 0, 1);
        memcpy(original, a.values, sizeof(original));
        CHECK(apply(fileOps, DRIVERS, 0, &why) == 1);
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
        CHECK(apply(fileOps, DRIVERS, 1, &why) == 1);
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
          !strcmp(names, "a b c private legacy"));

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
          !strcmp(names, "shared copy"));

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
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "svc1"));

    inuseInit(&s);
    s.names[0] = "copy"; s.names[1] = "similar"; s.names[2] = "elsewhere";
    s.open[0] = s.open[1] = s.open[2] = s.path[0] = s.path[1] = s.path[2] = 1;
    s.paths[0] = "System32\\Drivers\\WKL12345.SYS";
    s.paths[1] = "System32\\Drivers\\WKL1G2B3.SYS";
    s.paths[2] = "D:\\foo\\WKL12345.SYS";
    s.names[3] = "rooted"; s.open[3] = s.path[3] = 1;
    s.paths[3] = "\\SystemRoot\\System32\\Drivers\\wku1a2b3.sys";
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "copy rooted"));
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_NONE && names[0] == 0);
    s.params[2] = s.image[2] = 1;
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "copy elsewhere rooted"));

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

    inuseInit(&s);
    s.names[0] = "ndis"; s.names[1] = "wdm"; s.names[2] = "elsewhere";
    s.open[0] = s.open[1] = s.open[2] = s.path[0] = s.path[1] = s.path[2] = 1;
    s.paths[0] = "\\SystemRoot\\System32\\Drivers\\wnk1a2b3.sys";
    s.paths[1] = "System32\\Drivers\\WKA12345.SYS";
    s.paths[2] = drivePath(elsewhere, sizeof(elsewhere), "\\foo\\WNN1A2B3.SYS");
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "ndis"));
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "wdm"));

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

static HcHost hostOps = {
    NULL, hostRemove, hostOpen, hostCreate, hostStop, hostDelete,
    hostClose, hostPresent, hostPrepare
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
    "HKLM,,Ignored,,ignored\r\n"
    "[HardwareValues]\r\n"
    "HKR,,Hint,,hardware\r\n"
    "[InterfaceSettings]\r\n"
    "AddReg = InterfaceValues\r\n"
    "[InterfaceValues]\r\n"
    "HKR,,FriendlyName,,\"Wave, Primary\"\r\n"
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
    "PCI\\VEN_0100&DEV_0001: install section Main.NTX86\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Count\" | REG_DWORD | 42\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"ByteCount\" | REG_DWORD | 298\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver\\Parameters | \"Label\" | REG_SZ | \"hello; world, again\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Library\" | REG_EXPAND_SZ | \"%SystemRoot%\\\\System32\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Names\" | REG_MULTI_SZ | [\"first, name\", \"second; name\"]\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Bytes\" | REG_BINARY | 01 FF\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver\\Parameters | \"Obsolete\" | delete\n"
    "  HKLM\\" INF_TEST_X86 "\\Hardware | \"Hint\" | REG_SZ | \"hardware\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Interfaces\\Wave,Main | \"FriendlyName\" | REG_SZ | \"Wave, Primary\"\n"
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
#define INF_TEST_CLASS(key) TEXT_VALUE(key, "Class", "Media"), \
    TEXT_VALUE(key, "ClassGuid", "{12345678-0000-0000-0000-000000000001}")

static const struct {
    const char *key, *name;
    INFTYPE type;
    const char *data;
    size_t size;
} infWrites[] = {
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Count", INF_DWORD, "\x2a\0\0\0"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "ByteCount", INF_DWORD, "\x2a\x01\0\0"),
    TEXT_VALUE(INF_TEST_X86 "\\Driver\\Parameters", "Label", "hello; world, again"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Library", INF_EXPAND_SZ, "%SystemRoot%\\System32\0"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Names", INF_MULTI_SZ, "first, name\0second; name\0\0"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Bytes", INF_BINARY, "\x01\xff"),
    {INF_TEST_X86 "\\Driver\\Parameters", "Obsolete", INF_SZ, NULL, 0},
    TEXT_VALUE(INF_TEST_X86 "\\Hardware", "Hint", "hardware"),
    TEXT_VALUE(INF_TEST_X86 "\\Interfaces\\Wave,Main", "FriendlyName", "Wave, Primary"),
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
    INFOPS ops = {&record, infRecordCreate, infRecordSet, infRecordRemove, infRecordClose, NULL};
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
    INFOPS ops = {&record, infRecordCreate, infRecordSet, infRecordRemove, infRecordClose, NULL};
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
        INFOPS counting = {&count, infCountCreate, infCountSet, infCountRemove, infCountClose, NULL};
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

#include "hostctl_registry_test.c"

static void ndis6Command(void)
{
    char *args[] = { "HOSTCTL", "ndis6", "STATUS", "0007", "vendor.sys" };
    unsigned long level;
    CHECK(HcNdis6Command(2, args, &level) == HC_NDIS6_STATUS);
    CHECK(HcNdis6Command(3, args, &level) == HC_NDIS6_STATUS);
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_IMAGE_STATUS);
    CHECK(HcNdis6Command(5, args, &level) == HC_NDIS6_USAGE);
    args[2] = "on";
    CHECK(HcNdis6Command(3, args, &level) == HC_NDIS6_ON);
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_USAGE);
    args[2] = "off";
    CHECK(HcNdis6Command(3, args, &level) == HC_NDIS6_OFF);
    args[2] = "version";
    args[3] = "6.0";
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_VERSION && level == 0x600);
    args[3] = "6.1";
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_VERSION && level == 0x601);
    args[3] = "6.20";
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_VERSION && level == 0x614);
    args[3] = "auto";
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_VERSION && !level);
    args[3] = "6.30";
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_USAGE);
    args[3] = "5.1";
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_USAGE);
    args[2] = "image"; args[3] = "0007";
    CHECK(HcNdis6Command(5, args, &level) == HC_NDIS6_IMAGE);
    args[4] = "..\\vendor.sys";
    CHECK(HcNdis6Command(5, args, &level) == HC_NDIS6_USAGE);
    args[2] = "adopt";
    CHECK(HcNdis6Command(5, args, &level) == HC_NDIS6_ADOPT);
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_USAGE);
    CHECK(HcNdis6Command(3, args, &level) == HC_NDIS6_ADOPT_ALL);
    args[2] = "release";
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_RELEASE);
    CHECK(HcNdis6Command(3, args, &level) == HC_NDIS6_RELEASE_ALL);
    args[2] = "LIST";
    CHECK(HcNdis6Command(3, args, &level) == HC_NDIS6_LIST);
    CHECK(HcNdis6Command(4, args, &level) == HC_NDIS6_USAGE);
    args[2] = "release";
    CHECK(HcNdis6Command(5, args, &level) == HC_NDIS6_USAGE);
    args[2] = "image";
    args[4] = "vendor.sys.bak";
    CHECK(HcNdis6Command(5, args, &level) == HC_NDIS6_USAGE);
    CHECK(!strcmp(HcNdis6Key(4, 0, 0), "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(!strcmp(HcNdis6Key(4, 0, 1), "System\\CurrentControlSet\\Services\\WinWdm"));
    CHECK(!strcmp(HcNdis6Key(4, 10, 1),
        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"));
    CHECK(!strcmp(HcNdis6Key(4, 90, 1), HcNdis6Key(4, 10, 1)));
    /* WKN6.SYS reads NdisMaxLevel from the WDMHOST service key on 2000, XP,
     * Server 2003 and Vista (src/ndis/wkn6sys.c, wkn6vsys.c; record 0117). */
    CHECK(!strcmp(HcNdis6Key(3, 51, 0), "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(!strcmp(HcNdis6Key(5, 0, 0), "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(!strcmp(HcNdis6Key(5, 1, 0), "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(!strcmp(HcNdis6Key(5, 2, 0), "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(!strcmp(HcNdis6Key(6, 0, 0), "System\\CurrentControlSet\\Services\\WDMHOST"));
    /* SYSTEM.INI on Windows 95 (WINWDM.386) and on 98 and Me (WKN51.VXD,
     * record 0119, section 4.8); the registry on every NT. */
    CHECK(HcNdis6LevelIni(1) && !HcNdis6LevelIni(0));
    /* WkNdis6Disabled is read on route A only (WKNDIS6.SYS). */
    CHECK(HcNdis6SwitchApplies(3, 51, 0) && HcNdis6SwitchApplies(4, 0, 0) && HcNdis6SwitchApplies(4, 0, 1));
    CHECK(!HcNdis6SwitchApplies(5, 1, 0) && !HcNdis6SwitchApplies(6, 0, 0) &&
          !HcNdis6SwitchApplies(4, 10, 1) && !HcNdis6SwitchApplies(4, 90, 1));
    /* HOSTCTL maxlevel ndis: 5.x is refused from NT 5.0 on, where only WKN6.SYS reads it. */
    /* Arguments: the system's major version, whether it is 9x, the level (0 for auto). */
    CHECK(HcMaxLevelNdisApplies(4, 0, 0x500) && HcMaxLevelNdisApplies(3, 0, 0x501));
    CHECK(!HcMaxLevelNdisApplies(5, 0, 0x500) && !HcMaxLevelNdisApplies(5, 0, 0x501) &&
          !HcMaxLevelNdisApplies(6, 0, 0x501));
    CHECK(HcMaxLevelNdisApplies(5, 0, 0) && HcMaxLevelNdisApplies(5, 0, 0x600) &&
          HcMaxLevelNdisApplies(5, 0, 0x601) && HcMaxLevelNdisApplies(6, 0, 0x614));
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
    /* A command given WDMHOST as its service (svcload, ndis6 image, wdm120 and ndis51 adopt):
     * refused from Windows 2000 on, in any case; other names and older systems as before. */
    CHECK(HcHostServiceRefused("WDMHOST", 0x08930005UL) && HcHostServiceRefused("wdmhost", 0x0A280105UL) &&
          HcHostServiceRefused("WdmHost", 0x00000105UL) && HcHostServiceRefused("WDMHOST", 0x17700006UL));
    CHECK(!HcHostServiceRefused("WDMHOST", 0x05650004UL) && !HcHostServiceRefused("WDMHOST", 0x02100A03UL) &&
          !HcHostServiceRefused("WDMHOST", 0xC0000A04UL));
    CHECK(!HcHostServiceRefused("WKKSION", 0x0A280105UL) && !HcHostServiceRefused("WDMHOST2", 0x0A280105UL) &&
          !HcHostServiceRefused("WDMHOS", 0x0A280105UL) && !HcHostServiceRefused("", 0x0A280105UL));
}

/* HOSTCTL ndis51 oldstub: only v1.2's WKN51K.SYS, by size and SHA-256. */
static void oldStub(void)
{
    static const char v12[] = "e367b08b1a4ed5c85ea6860b54ba83c2aea480b4f364582cdb322e42533ccf24";
    unsigned char digest[32];
    char hex[65];
    unsigned i;
    for (i = 0; i < 32; ++i) sprintf(hex + 2 * i, "%02x", hcV12Wkn51k[i]);
    CHECK(!strcmp(hex, v12));
    CHECK(HC_V12_WKN51K_SIZE == 57344UL);
    memcpy(digest, hcV12Wkn51k, sizeof(digest));
    CHECK(HcOldStub(HC_V12_WKN51K_SIZE, digest) == HC_OLDSTUB_V12);
    CHECK(HcOldStub(HC_V12_WKN51K_SIZE - 1, digest) == HC_OLDSTUB_OTHER);
    CHECK(HcOldStub(HC_V12_WKN51K_SIZE + 1, digest) == HC_OLDSTUB_OTHER);
    for (i = 0; i < 32; ++i) {
        digest[i] ^= 1;
        CHECK(HcOldStub(HC_V12_WKN51K_SIZE, digest) == HC_OLDSTUB_OTHER);
        digest[i] ^= 1;
    }
    CHECK(HC_OLDSTUB_V12 == 0 && HC_OLDSTUB_ABSENT == 1 && HC_OLDSTUB_OTHER == 2 &&
          HC_OLDSTUB_UNREADABLE == 3);
    /* The digest HOSTCTL computes is SHA-256 (FIPS 180-2 "abc" vector). */
    WkSha256("abc", 3, digest);
    for (i = 0; i < 32; ++i) sprintf(hex + 2 * i, "%02x", digest[i]);
    CHECK(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    {
        unsigned char *image = (unsigned char *)calloc(HC_V12_WKN51K_SIZE + 1, 1);
        const char *path = getenv("HOSTCTL_V12_WKN51K");
        CHECK(image != NULL);
        if (image) {
            CHECK(HcOldStubImage(image, HC_V12_WKN51K_SIZE) == HC_OLDSTUB_OTHER);
            CHECK(HcOldStubImage(image, HC_V12_WKN51K_SIZE - 1) == HC_OLDSTUB_OTHER);
            /* With the payload extracted from the tagged v1.2 DESKTOP\SETUP.EXE
             * (NDIS\WKN51K.TMP), the whole pipeline takes it and no altered copy. */
            if (path) {
                FILE *f = fopen(path, "rb");
                size_t got = f ? fread(image, 1, HC_V12_WKN51K_SIZE + 1, f) : 0;
                if (f) fclose(f);
                CHECK(got == HC_V12_WKN51K_SIZE);
                CHECK(HcOldStubImage(image, (unsigned long)got) == HC_OLDSTUB_V12);
                image[got / 2] ^= 0x80;
                CHECK(HcOldStubImage(image, (unsigned long)got) == HC_OLDSTUB_OTHER);
                printf("oldstub: v1.2 payload %s read and matched\n", path);
            }
            free(image);
        }
    }
}

/* ------------------------------------------------ native-load check */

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

/* ------------------------------------------------ Windows 95 Net adoption */

#define N95_TAG 0x740
typedef struct {
    const char *instance, *leaf;
    HcValue values[HC_95_VALUES];
    Image driver, template, copy;
    char trace[32];
    unsigned steps, failAt, failAgainAt;
    int readFault, vendorStatus, templateStatus, hasCopy, copyAppears, referenceFault;
    const char *otherValue;
} N95Fake;

static void n95Value(N95Fake *fake, int field, const char *text)
{
    HcValue *v = &fake->values[field];
    memset(v, 0, sizeof(*v));
    if (!text) return;
    v->present = v->type = 1;
    v->size = (unsigned long)strlen(text) + 1;
    memcpy(v->data, text, v->size);
}

static void n95Init(N95Fake *fake, const char *instance)
{
    static const char *const imports[] = {"TableName", "SupplementName"};
    unsigned char *b;
    memset(fake, 0, sizeof(*fake));
    fake->instance = instance;
    fake->leaf = "vEnDoR.SyS";
    fake->readFault = -1;
    fake->vendorStatus = fake->templateStatus = 1;
    n95Value(fake, HC_95_VXDS, fake->leaf);
    n95Value(fake, HC_95_LOADER, "*NdIs");
    buildImporter(&fake->driver, imports, 2, NULL, 0, 1, "OTHER.SYS");
    memset(fake->driver.bytes + 0x214, 0, 20);
    strcpy((char *)fake->driver.bytes + 0x280, "nDiS.SyS");
    buildImporter(&fake->template, imports, 1, NULL, 0, 0, "OTHER.SYS");
    b = fake->template.bytes;
    memset(b + 0x214, 0, 20);
    /* Named export in the space following the import names. */
    put32(b + 0x98 + 96, 0x3400);
    put32(b + 0x98 + 100, 0x100);
    put32(b + 0x610, 1);
    put32(b + 0x614, 1);
    put32(b + 0x618, 1);
    put32(b + 0x61C, 0x3440);
    put32(b + 0x620, 0x3450);
    put32(b + 0x624, 0x3460);
    put32(b + 0x640, 0x3300);
    put32(b + 0x650, 0x3470);
    strcpy((char *)b + 0x670, imports[1]);
    memcpy(b + N95_TAG, "RDCN95-TARGET", sizeof("RDCN95-TARGET"));
}

static int n95Step(N95Fake *fake, char operation)
{
    CHECK(fake->steps < sizeof(fake->trace) - 1);
    fake->trace[fake->steps++] = operation;
    return fake->steps != fake->failAt && fake->steps != fake->failAgainAt;
}

static void n95ResetTrace(N95Fake *fake, unsigned failAt)
{
    memset(fake->trace, 0, sizeof(fake->trace));
    fake->steps = 0;
    fake->failAt = failAt;
    fake->failAgainAt = 0;
}

static void n95CopyName(const N95Fake *fake, char path[sizeof("SYSTEM\\RDC50000.SYS")])
{
    strcpy(path, "SYSTEM\\RDC50000.SYS");
    memcpy(path + sizeof("SYSTEM\\RDC5") - 1, fake->instance, 4);
}

static int n95Read(void *context, int field, HcValue *value)
{
    N95Fake *fake = context;
    if (field == fake->readFault) return -1;
    *value = fake->values[field];
    return value->present;
}

static int n95Write(void *context, int field, const HcValue *value)
{
    N95Fake *fake = context;
    static const char set[] = "VOI", clear[] = "voi";
    CHECK(field >= HC_95_VXDS && field <= HC_95_IMAGE);
    if (!n95Step(fake, value->present ? set[field] : clear[field])) return 0;
    fake->values[field] = *value;
    return 1;
}

static int n95ReadFile(void *context, const char *path, unsigned char **data, unsigned long *size)
{
    N95Fake *fake = context;
    char vendor[HC_PATH_CAP], copy[sizeof("SYSTEM\\RDC50000.SYS")];
    const Image *file;
    int status;
    CHECK(hcJoin(vendor, "SYSTEM", fake->leaf));
    n95CopyName(fake, copy);
    if (!strcmp(path, copy)) {
        file = &fake->copy;
        status = fake->hasCopy;
    } else if (!strcmp(path, "SYSTEM\\RDCN95.SYS")) {
        file = &fake->template;
        status = fake->templateStatus;
    } else {
        CHECK(!strcmp(path, vendor));
        file = &fake->driver;
        status = fake->vendorStatus;
    }
    if (status != 1) return status;
    *size = file->size;
    *data = malloc(*size ? *size : 1);
    if (!*data) abort();
    memcpy(*data, file->bytes, *size);
    return 1;
}

static int n95ReferencesCopy(void *context, const char *copyName)
{
    N95Fake *fake = context;
    int i;
    if (fake->referenceFault) return -1;
    for (i = 0; i < HC_95_VALUES; ++i) {
        const HcValue *value = &fake->values[i];
        if (hc95ValueNamesCopy(value, copyName)) return 1;
    }
    if (fake->otherValue) {
        HcValue value;
        memset(&value, 0, sizeof(value));
        value.present = 1;
        value.type = 7; /* REG_MULTI_SZ */
        value.size = (unsigned long)strlen(fake->otherValue) + 1;
        value.largeData = (const unsigned char *)fake->otherValue;
        return hc95ValueNamesCopy(&value, copyName);
    }
    return 0;
}

static int n95Copy(void *context, const char *path, const unsigned char *data, unsigned long size)
{
    N95Fake *fake = context;
    char expected[sizeof("SYSTEM\\RDC50000.SYS")];
    int wrote = n95Step(fake, 'C');
    n95CopyName(fake, expected);
    CHECK(!strcmp(path, expected));
    CHECK(size == fake->template.size && !memcmp(data, fake->template.bytes, size));
    if (fake->copyAppears) fake->hasCopy = 1;
    if (fake->hasCopy) return 0;
    fake->hasCopy = 1;
    fake->copy.size = wrote ? size : size / 2;
    memcpy(fake->copy.bytes, data, fake->copy.size);
    return wrote ? 1 : -1;
}

static int n95Patch(void *context, unsigned long offset, const char *target)
{
    N95Fake *fake = context;
    CHECK(fake->hasCopy && offset == N95_TAG + 16);
    if (!n95Step(fake, 'P')) return 0;
    memcpy(fake->copy.bytes + offset, target, 16);
    return 1;
}

static int n95Remove(void *context, const char *path)
{
    N95Fake *fake = context;
    char expected[sizeof("SYSTEM\\RDC50000.SYS")];
    n95CopyName(fake, expected);
    CHECK(!strcmp(path, expected));
    if (!n95Step(fake, 'D')) return 0;
    fake->hasCopy = 0;
    return 1;
}

static int n95Apply(N95Fake *fake, int mode, const char **why)
{
    HcNdis95Ops ops = {fake, n95Read, n95Write, n95ReadFile, n95ReadFile,
                       n95ReferencesCopy, n95Copy, n95Patch, n95Remove};
    return HcNdis95Net(&ops, "SYSTEM", fake->instance, mode, why);
}

static void n95EligibilityCases(void)
{
    static const char *const leaves[] = {
        "vendor.sys other.sys", "vendor.sys,other.sys", "ven,d.sys",
        "SYSTEM\\v.sys", "longvendor.sys", "vendor.vxd", "NUL.SYS"
    };
    static const char *const refusals[] = {
        "DevLoader", "8.3", "absent", "PE32", "PE32", "PE32",
        "nDiS.SyS!UnknownName", "do not qualify", "nDiS.SyS!#1", "nDiS.SyS!supplementName", "PE32"
    };
    N95Fake fake;
    const char *why;
    unsigned i;
    for (i = 0; i < sizeof(leaves) / sizeof(leaves[0]); ++i) {
        n95Init(&fake, "0007");
        n95Value(&fake, HC_95_VXDS, leaves[i]);
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_SKIP && strstr(why, "8.3"));
        CHECK(!fake.steps && !fake.hasCopy);
    }
    for (i = 0; i < sizeof(refusals) / sizeof(refusals[0]); ++i) {
        unsigned char *b;
        n95Init(&fake, "0007");
        b = fake.driver.bytes;
        switch (i) {
        case 0: n95Value(&fake, HC_95_LOADER, "*other"); break;
        case 1: n95Value(&fake, HC_95_VXDS, NULL); break;
        case 2: fake.vendorStatus = 0; break;
        case 3: b[0] = 0; break;
        case 4: put16(b + 0x84, 0x8664); break;
        case 5: /* Foreign descriptor even with an empty lookup table. */
            put32(b + 0x214, 0x3184);
            put32(b + 0x214 + 12, 0x3090);
            put32(b + 0x214 + 16, 0x3184);
            break;
        case 6: strcpy((char *)b + 0x402, "UnknownName"); break;
        case 7: put32(b + 0x304, 0); break;
        case 8: put32(b + 0x304, 0x80000001UL); break;
        case 9: strcpy((char *)b + 0x422, "supplementName"); break;
        case 10: put16(b + 0x98, 0x20B); break;
        }
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) ==
              (i == 6 || i == 8 || i == 9 ? HC_95_UNANSWERED : HC_95_SKIP) &&
              strstr(why, refusals[i]));
        CHECK(!fake.steps && !fake.hasCopy);
    }
    for (i = 0; i < 4; ++i) {
        n95Init(&fake, "0007");
        if (i == 0) fake.template.bytes[N95_TAG] = 0;
        if (i == 1) memcpy(fake.template.bytes + N95_TAG - 32, fake.template.bytes + N95_TAG, 32);
        if (i == 2) fake.template.bytes[N95_TAG + 31] = 1;
        if (i == 3) memcpy(fake.template.bytes + fake.template.size - 16, fake.template.bytes + N95_TAG, 16);
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_FAILED && strstr(why, "target tag"));
        CHECK(!fake.steps && !fake.hasCopy);
    }
    n95Init(&fake, "0007");
    fake.templateStatus = 0;
    CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_FAILED && !fake.steps);
    n95Init(&fake, "0007");
    put32(fake.template.bytes + 0x304, 0x3220);
    strcpy((char *)fake.template.bytes + 0x422, "SupplementName");
    CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_SKIP && !fake.steps);
    n95Init(&fake, "0007");
    put32(fake.driver.bytes + 0x300, 0x3220);
    put32(fake.driver.bytes + 0x304, 0);
    CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_CHANGED && !strcmp(fake.trace, "CPOIV"));
}

static void n95TransactionCases(void)
{
    static const char *const adoptTrace[] = {"CPOIV", "CD", "CPD", "CPOD", "CPOIoD", "CPOIVioD"};
    static const char *const releaseTrace[] = {"VioD", "V", "ViV", "VioIV", "VioDOIV"};
    static const char original[] = "vEnDoR.SyS", copy[] = "RDC50007.SYS";
    static const char target[16] = "VENDOR.SYS";
    N95Fake fake;
    HcValue before[HC_95_VALUES];
    const char *why;
    unsigned i;

    for (i = 1; i < sizeof(adoptTrace) / sizeof(adoptTrace[0]); ++i) {
        n95Init(&fake, "0007");
        memcpy(before, fake.values, sizeof(before));
        n95ResetTrace(&fake, i);
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_FAILED);
        CHECK(!strcmp(fake.trace, adoptTrace[i]) && !fake.hasCopy);
        CHECK(!memcmp(before, fake.values, sizeof(before)));
    }

    n95Init(&fake, "0007");
    fake.copyAppears = 1; /* CREATE_NEW refused a file created after the check. */
    CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_FAILED && strstr(why, copy));
    CHECK(!strcmp(fake.trace, "C") && fake.hasCopy && !fake.values[HC_95_IMAGE].present);
    n95Init(&fake, "0007");
    n95ResetTrace(&fake, 5);
    fake.failAgainAt = 6; /* Undo of the image value also fails. */
    CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_FAILED && strstr(why, "rollback failed"));
    CHECK(!strcmp(fake.trace, adoptTrace[5]) && !fake.hasCopy && fake.values[HC_95_IMAGE].present);

    for (i = 0; i < sizeof(releaseTrace) / sizeof(releaseTrace[0]); ++i) {
        n95Init(&fake, "0007");
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_CHANGED && !strcmp(why, "adopted"));
        CHECK(!strcmp(fake.trace, adoptTrace[0]) && fake.hasCopy);
        CHECK(!memcmp(fake.copy.bytes + N95_TAG + 16, target, sizeof(target)));
        CHECK(!memcmp(fake.copy.bytes, fake.template.bytes, N95_TAG + 16));
        CHECK(!memcmp(fake.copy.bytes + N95_TAG + 32, fake.template.bytes + N95_TAG + 32,
                      fake.copy.size - N95_TAG - 32));
        CHECK(!strcmp(hc95String(&fake.values[HC_95_VXDS]), copy));
        CHECK(!strcmp(hc95String(&fake.values[HC_95_ORIGINAL]), original));
        CHECK(!strcmp(hc95String(&fake.values[HC_95_IMAGE]), original));

        n95ResetTrace(&fake, i);
        n95Value(&fake, HC_95_VXDS, "rdc50007.sys");
        n95Value(&fake, HC_95_IMAGE, "VENDOR.SYS");
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_ADOPTED && !strcmp(why, "already adopted"));
        CHECK(hc95SingleExit(HC_95_ADOPT, HC_95_ADOPTED) == 0);
        CHECK(hc95SingleExit(HC_95_ADOPT, HC_95_SKIP) == 1);
        CHECK(hc95SingleExit(HC_95_ADOPT, HC_95_UNANSWERED) == 1);
        CHECK(hc95SingleExit(HC_95_RELEASE, HC_95_SKIP) == 0);
        CHECK(!fake.steps);
        memcpy(before, fake.values, sizeof(before));
        CHECK(n95Apply(&fake, HC_95_RELEASE, &why) == (i ? HC_95_FAILED : HC_95_CHANGED));
        CHECK(!strcmp(fake.trace, releaseTrace[i]));
        CHECK(fake.hasCopy == (i != 0));
        if (i) CHECK(!memcmp(before, fake.values, sizeof(before)));
        else {
            CHECK(!strcmp(hc95String(&fake.values[HC_95_VXDS]), original));
            CHECK(!fake.values[HC_95_IMAGE].present && !fake.values[HC_95_ORIGINAL].present);
            n95ResetTrace(&fake, 0);
            CHECK(n95Apply(&fake, HC_95_RELEASE, &why) == HC_95_SKIP && !strcmp(why, "not adopted"));
            CHECK(!fake.steps);
        }
    }

    n95Init(&fake, "0007");
    fake.hasCopy = 1;
    n95Value(&fake, HC_95_VXDS, copy);
    n95Value(&fake, HC_95_ORIGINAL, "vendor.sys");
    n95Value(&fake, HC_95_IMAGE, "wrong.sys");
    CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_FAILED);
    CHECK(n95Apply(&fake, HC_95_RELEASE, &why) == HC_95_FAILED);
    CHECK(!fake.steps && fake.hasCopy);
}

static void n95LeftoverCases(void)
{
    N95Fake fake;
    const char *why;
    unsigned i;
    for (i = 0; i < 19; ++i) {
        int mode = i % 2 ? HC_95_RELEASE : HC_95_ADOPT;
        n95Init(&fake, "0007");
        fake.hasCopy = 1;
        fake.copy = fake.template;
        if (i >= 2) memcpy(fake.copy.bytes + N95_TAG + 16, "VENDOR.SYS", sizeof("VENDOR.SYS"));
        if (i == 4) fake.copy.bytes[N95_TAG] = 0;
        if (i == 5) memcpy(fake.copy.bytes + N95_TAG - 32, fake.copy.bytes + N95_TAG, 32);
        if (i == 6 || i == 18)
            memcpy(fake.copy.bytes + N95_TAG + 16, "OTHER.SYS", sizeof("OTHER.SYS"));
        if (i == 18) mode = HC_95_RELEASE;
        if (i == 7) {
            memset(fake.copy.bytes + N95_TAG + 16, 0, 16);
            n95Value(&fake, HC_95_VXDS, "vendor.sys,rdc50007.sys");
        }
        if (i == 8 || i == 9) fake.otherValue = "other.sys, SYSTEM\\rdc50007.sys";
        if (i == 10) fake.referenceFault = 1;
        if (i == 11) fake.failAt = 1;
        if (i == 12 || i == 13)
            memset(fake.copy.bytes + N95_TAG + 16, 'X', 16);
        if (i == 14 || i == 15) fake.copy.size = N95_TAG + 16;
        if (i == 16) fake.copy.size = 0;
        if (i == 17) {
            n95Value(&fake, HC_95_LOADER, "rdc50007.sys");
            fake.values[HC_95_LOADER].type = 3; /* REG_BINARY */
        }
        if (i < 4 || i == 6 || (i >= 12 && i != 16)) {
            CHECK(n95Apply(&fake, mode, &why) == HC_95_CHANGED);
            CHECK(strstr(why, mode == HC_95_RELEASE ? "leftover copy removed" : "leftover copy replaced"));
            CHECK(!strcmp(fake.trace, mode == HC_95_RELEASE ? "D" : "DCPOIV"));
            CHECK(fake.hasCopy == (mode == HC_95_ADOPT));
        } else {
            CHECK(n95Apply(&fake, mode, &why) == HC_95_FAILED && strstr(why, "RDC50007.SYS"));
            CHECK(fake.steps == (i == 11 ? 1U : 0U) && fake.hasCopy);
            if (i >= 7 && i <= 9) CHECK(strstr(why, "named by an instance value"));
        }
    }
}

static void n95StaleCases(void)
{
    static const char target[16] = "NEW!NIC.SYS";
    static const char *const trace[] = {"ioD", "i", "ioI", "ioDOI"};
    N95Fake fake;
    HcValue before[HC_95_VALUES];
    const char *why;
    unsigned i;

    for (i = 0; i < sizeof(trace) / sizeof(trace[0]); ++i) {
        n95Init(&fake, "0007");
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_CHANGED);
        n95Value(&fake, HC_95_VXDS, "new!nic.sys");
        memcpy(before, fake.values, sizeof(before));
        CHECK(n95Apply(&fake, HC_95_INUSE, &why) == HC_95_SKIP);
        n95ResetTrace(&fake, i);
        CHECK(n95Apply(&fake, HC_95_RELEASE, &why) == (i ? HC_95_FAILED : HC_95_CHANGED));
        CHECK(!strcmp(fake.trace, trace[i]) && fake.hasCopy == (i != 0));
        CHECK(!memcmp(&before[HC_95_VXDS], &fake.values[HC_95_VXDS], sizeof(HcValue)));
        if (i) CHECK(!memcmp(before, fake.values, sizeof(before)));
        else CHECK(!fake.values[HC_95_IMAGE].present && !fake.values[HC_95_ORIGINAL].present);
    }

    for (i = 0; i <= 2; ++i) {
        n95Init(&fake, "0007");
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_CHANGED);
        fake.leaf = "new!nic.sys";
        n95Value(&fake, HC_95_VXDS, fake.leaf);
        n95Value(&fake, HC_95_IMAGE, NULL); /* even one saved value makes this stale */
        n95Value(&fake, HC_95_ORIGINAL, ""); /* damaged saved vendor */
        n95ResetTrace(&fake, i == 2 ? 8 : 0);
        fake.vendorStatus = i == 1 ? 0 : 1;
        CHECK(n95Apply(&fake, HC_95_ADOPT, &why) ==
              (i == 0 ? HC_95_CHANGED : i == 1 ? HC_95_SKIP : HC_95_FAILED));
        if (!i) {
            CHECK(!strcmp(fake.trace, "ioDCPOIV") && fake.hasCopy);
            CHECK(!memcmp(fake.copy.bytes + N95_TAG + 16, target, sizeof(target)));
            CHECK(hc95String(&fake.values[HC_95_ORIGINAL]) &&
                  !strcmp(hc95String(&fake.values[HC_95_ORIGINAL]), fake.leaf));
        } else {
            CHECK(!strcmp(fake.trace, i == 1 ? "ioD" : "ioDCPOIVioD") && !fake.hasCopy);
            CHECK(!strcmp(hc95String(&fake.values[HC_95_VXDS]), fake.leaf));
            CHECK(!fake.values[HC_95_IMAGE].present && !fake.values[HC_95_ORIGINAL].present);
        }
    }
}

static void n95UnusableCases(void)
{
    N95Fake fake;
    HcValue vxds;
    const char *why;
    unsigned i;
    int mode;
    for (mode = HC_95_ADOPT; mode <= HC_95_RELEASE; ++mode) {
        for (i = 0; i < 6; ++i) {
            n95Init(&fake, "0007");
            CHECK(n95Apply(&fake, HC_95_ADOPT, &why) == HC_95_CHANGED);
            n95Value(&fake, HC_95_VXDS, i == 0 ? "" : "vendor.sys");
            if (i == 1) ++fake.values[HC_95_VXDS].size;
            if (i == 2) fake.values[HC_95_VXDS].type = 2; /* REG_EXPAND_SZ */
            if (i == 3) fake.values[HC_95_VXDS].type = 3; /* REG_BINARY */
            if (i == 5) fake.copy.bytes[N95_TAG] = 0;
            vxds = fake.values[HC_95_VXDS];
            n95ResetTrace(&fake, i == 4 ? 2 : 0);
            if (i >= 4) {
                CHECK(n95Apply(&fake, mode, &why) == HC_95_FAILED);
                CHECK(hc95SingleExit(mode, HC_95_FAILED) == 1);
                CHECK(fake.hasCopy && fake.values[HC_95_IMAGE].present &&
                      fake.values[HC_95_ORIGINAL].present);
                if (i == 5) CHECK(strstr(why, "RDC50007.SYS") && !fake.steps);
            } else {
                CHECK(n95Apply(&fake, mode, &why) ==
                      (mode == HC_95_ADOPT ? HC_95_SKIP : HC_95_CHANGED));
                CHECK(!strcmp(fake.trace, "ioD") && !fake.hasCopy);
                CHECK(!fake.values[HC_95_IMAGE].present && !fake.values[HC_95_ORIGINAL].present);
            }
            CHECK(!memcmp(&vxds, &fake.values[HC_95_VXDS], sizeof(vxds)));
        }
    }
}

typedef struct {
    N95Fake instances[3];
    unsigned attempted, reported, enumError;
    unsigned names;
    char firstReason[HC_VALUE_CAP];
    char lastReason[HC_VALUE_CAP];
} N95ListFake;

static int n95ListNext(void *context, unsigned index, char *name, int capacity)
{
    N95ListFake *list = context;
    CHECK(capacity >= 5);
    if (!index) strcpy(name, "not an instance");
    else if (index <= 3) strcpy(name, list->instances[index - 1].instance);
    else return list->enumError ? -1 : 0;
    return 1;
}

static int n95ListApply(void *context, const char *name, int mode, const char **why)
{
    N95ListFake *list = context;
    unsigned i;
    for (i = 0; i < 3; ++i) {
        if (strcmp(name, list->instances[i].instance)) continue;
        ++list->attempted;
        return n95Apply(&list->instances[i], mode, why);
    }
    CHECK(0);
    *why = "unexpected instance";
    return HC_95_FAILED;
}

static void n95ListReport(void *context, const char *name, const char *why)
{
    N95ListFake *list = context;
    CHECK(why && *why);
    if (!list->reported++)
        snprintf(list->firstReason, sizeof(list->firstReason), "%s", why);
    snprintf(list->lastReason, sizeof(list->lastReason), "%s", why);
    if (name) list->names |= 1U << (name[3] - '0');
    else CHECK(list->enumError && strstr(why, "enumerate"));
}

static void n95UnansweredScan(void)
{
    N95ListFake fake;
    HcNdis95List list = {&fake, n95ListNext, n95ListApply, n95ListReport};
    memset(&fake, 0, sizeof(fake));
    n95Init(&fake.instances[0], "0000");
    n95Init(&fake.instances[1], "0001");
    n95Init(&fake.instances[2], "0002");
    fake.instances[1].vendorStatus = fake.instances[2].vendorStatus = 0;
    strcpy((char *)fake.instances[0].driver.bytes + 0x402, "FirstUnknown");
    strcpy((char *)fake.instances[0].driver.bytes + 0x422, "SecondUnknown");
    CHECK(HcNdis95All(&list, HC_95_ADOPT) == 0 && fake.reported == 3 && fake.names == 7);
    CHECK(strstr(fake.firstReason, "nDiS.SyS!FirstUnknown") &&
          !strstr(fake.firstReason, "SecondUnknown"));
    CHECK(!strcmp(fake.lastReason, "vendor image is absent from SYSTEM"));
}

static void n95ListCases(void)
{
    static const char *const instances[] = {"0000", "0001", "0002"};
    N95ListFake fake;
    HcNdis95List list = {&fake, n95ListNext, n95ListApply, n95ListReport};
    const char *why;
    unsigned i;
    memset(&fake, 0, sizeof(fake));
    for (i = 0; i < 3; ++i) n95Init(&fake.instances[i], instances[i]);
    CHECK(HcNdis95All(&list, HC_95_INUSE) == 0 && fake.attempted == 3 && !fake.reported);

    ++fake.instances[0].values[HC_95_VXDS].size; /* extra NUL */
    n95Value(&fake.instances[1], HC_95_VXDS, "RDC50001.SYS");
    fake.instances[1].values[HC_95_VXDS].type = 2; /* REG_EXPAND_SZ */
    fake.instances[2].values[HC_95_VXDS].type = 3; /* REG_BINARY */
    CHECK(HcNdis95All(&list, HC_95_INUSE) == 0 && !fake.reported);
    CHECK(HcNdis95All(&list, HC_95_ADOPT) == 0 && fake.reported == 3 && fake.names == 7);
    CHECK(!fake.instances[0].steps && !fake.instances[1].steps && !fake.instances[2].steps);
    fake.reported = fake.names = 0;
    for (i = 0; i < 3; ++i) {
        n95Value(&fake.instances[i], HC_95_VXDS, fake.instances[i].leaf);
        fake.instances[i].vendorStatus = 0;
    }
    fake.attempted = 0;
    CHECK(HcNdis95All(&list, HC_95_ADOPT) == 0 && fake.attempted == 3 && fake.reported == 3);
    CHECK(!fake.instances[0].steps && !fake.instances[1].steps && !fake.instances[2].steps);
    fake.instances[0].vendorStatus = fake.instances[2].vendorStatus = 1;
    n95ResetTrace(&fake.instances[0], 1);
    CHECK(HcNdis95All(&list, HC_95_ADOPT) == 1 && fake.reported == 6 && fake.names == 7);
    CHECK(!fake.instances[0].hasCopy && !fake.instances[1].steps && fake.instances[2].hasCopy);

    n95ResetTrace(&fake.instances[0], 0);
    n95ResetTrace(&fake.instances[2], 0);
    fake.instances[2].leaf = "new!nic.sys";
    n95Value(&fake.instances[2], HC_95_VXDS, fake.instances[2].leaf);
    CHECK(HcNdis95All(&list, HC_95_ADOPT) == 0 && fake.reported == 9);
    CHECK(!strcmp(fake.instances[0].trace, "CPOIV") && !strcmp(fake.instances[2].trace, "ioDCPOIV"));
    CHECK(HcNdis95All(&list, HC_95_ADOPT) == 0 && fake.reported == 12);
    CHECK(!strcmp(fake.instances[0].trace, "CPOIV") && !strcmp(fake.instances[2].trace, "ioDCPOIV"));

    fake.reported = fake.names = 0;
    fake.instances[0].readFault = HC_95_IMAGE;
    CHECK(HcNdis95All(&list, HC_95_INUSE) == 1 && fake.reported == 2 && fake.names == 5);
    fake.instances[1].readFault = HC_95_VXDS;
    CHECK(HcNdis95All(&list, HC_95_INUSE) == 2);
    fake.instances[0].readFault = fake.instances[1].readFault = -1;
    fake.enumError = 1;
    CHECK(HcNdis95All(&list, HC_95_INUSE) == 2);
    fake.enumError = 0;
    for (i = 0; i < 3; ++i) n95ResetTrace(&fake.instances[i], 0);
    n95ResetTrace(&fake.instances[0], 4);
    n95Value(&fake.instances[2], HC_95_VXDS, "");
    CHECK(HcNdis95All(&list, HC_95_RELEASE) == 1);
    CHECK(!strcmp(fake.instances[0].trace, "VioDOIV") && !strcmp(fake.instances[2].trace, "ioD"));
    CHECK(!fake.instances[2].values[HC_95_ORIGINAL].present &&
          !fake.instances[2].values[HC_95_IMAGE].present);
    CHECK(fake.instances[0].hasCopy && !fake.instances[2].hasCopy);
    for (i = 0; i < 3; ++i) n95ResetTrace(&fake.instances[i], 0);
    CHECK(HcNdis95All(&list, HC_95_RELEASE) == 0);
    CHECK(!strcmp(fake.instances[0].trace, "VioD"));
    CHECK(!fake.instances[0].hasCopy && !fake.instances[1].steps && !fake.instances[2].steps);
    CHECK(HcNdis95All(&list, HC_95_INUSE) == 0);
    CHECK(n95Apply(&fake.instances[0], HC_95_RELEASE, &why) == HC_95_SKIP);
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

/* A system module: COUNT names (in the order given) for functions BASE ..
 * BASE + FUNCTIONS - 1, name i for ordinal BASE + i; function ZERO_AT (when
 * not -1) has a zero address, and function FORWARD_AT (when not -1)
 * forwards to FORWARD. One section ".edata" at RVA 0x3000, raw at 0x200:
 * the directory at 0x3000 (its size the whole section), the addresses at
 * 0x3040, the name pointers at 0x3080, the name ordinals at 0x30C0, the
 * names from 0x3100 and the forwarder string at 0x3500. */
static void buildExporter(Image *im, const char *const *names, int count, unsigned long base,
                          int functions, int zeroAt, int forwardAt, const char *forward)
{
    unsigned char *b;
    int i;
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
    put32(b + 0x98 + 96, 0x3000);
    put32(b + 0x98 + 100, 0x600);
    memcpy(b + 0x178, ".edata", 6);
    put32(b + 0x178 + 8, 0x800);
    put32(b + 0x178 + 12, 0x3000);
    put32(b + 0x178 + 16, 0x600);
    put32(b + 0x178 + 20, 0x200);
    put32(b + 0x200 + 16, base);
    put32(b + 0x200 + 20, (unsigned long)functions);
    put32(b + 0x200 + 24, (unsigned long)count);
    put32(b + 0x200 + 28, 0x3040);
    put32(b + 0x200 + 32, 0x3080);
    put32(b + 0x200 + 36, 0x30C0);
    for (i = 0; i < functions; ++i)
        put32(b + 0x240 + i * 4, i == zeroAt ? 0 : i == forwardAt ? 0x3500 : 0x1000 + (unsigned long)i);
    if (forward) strcpy((char *)b + 0x700, forward);
    for (i = 0; i < count; ++i) {
        put32(b + 0x280 + i * 4, 0x3100 + (unsigned long)i * 0x20);
        put16(b + 0x2C0 + i * 2, (unsigned)i);
        strcpy((char *)b + 0x300 + i * 0x20, names[i]);
    }
    im->size = 0x800;
}

typedef struct { char modules[6][16]; const char *names[6]; unsigned long ordinals[6]; int n; } NameWalk;

static int nameVisit(void *context, const char *module, const char *name, unsigned long ordinal)
{
    NameWalk *w = (NameWalk *)context;
    if (w->n < 6) {
        char *copy = NULL;
        if (name && (copy = (char *)malloc(strlen(name) + 1)) != NULL) strcpy(copy, name);
        snprintf(w->modules[w->n], sizeof(w->modules[0]), "%s", module);
        w->names[w->n] = copy;
        w->ordinals[w->n] = ordinal;
    }
    ++w->n;
    return 1;
}

/* The system's modules by file name; one may be unreadable. */
typedef struct {
    const char *names[4];
    const Image *images[4];
    const char *unreadable;
    int reads;
} Modules;

static int moduleRead(void *context, const char *name, int importerInDrivers,
                      unsigned char **data, unsigned long *size)
{
    Modules *m = (Modules *)context;
    Image hal;
    const Image *image = NULL;
    int i;
    (void)importerInDrivers;
    ++m->reads;
    if (m->unreadable && hcSame(m->unreadable, name)) return -1;
    for (i = 0; i < 4; ++i)
        if (m->names[i] && hcSame(m->names[i], name)) {
            image = m->images[i];
            break;
        }
    if (!image && hcSame(name, "hal.dll")) {
        buildExporter(&hal, NULL, 0, 1, 0, -1, -1, NULL);
        image = &hal;
    }
    if (!image) return 0;
    *data = (unsigned char *)malloc(image->size);
    if (!*data) return -1;
    memcpy(*data, image->bytes, image->size);
    *size = image->size;
    return 1;
}

static int kernelHalNtfsNext(void *context, unsigned index, HcLoadedImage *image)
{
    static const char *const paths[] = {
        "\\WINNT\\System32\\ntoskrnl.exe", "\\WINNT\\System32\\hal.dll", "Ntfs.sys"
    };
    const char *last;
    (void)context;
    if (index >= sizeof(paths) / sizeof(paths[0])) return 0;
    image->index = index;
    image->initOrder = 0;
    image->path = paths[index];
    last = strrchr(image->path, '\\');
    strcpy(image->file, last ? last + 1 : image->path);
    return 1;
}

/* The registry of the native-load check: per service its ImagePath, its
 * Parameters (1 there, 0 none, -1 cannot open), WkNdis51Image, the saved
 * WkNdis51OriginalImagePath, Start (-1 unreadable, -2 absent) and one string
 * read that fails (READ_FAIL names it); the device instances under Enum as
 * "BUS\ID\INSTANCE" with their Service; the files are drivers\NAME. */
enum { NATIVE_SERVICE_CAP = 10 };

typedef struct {
    const char *names[NATIVE_SERVICE_CAP];
    int open[NATIVE_SERVICE_CAP];
    const char *imagePath[NATIVE_SERVICE_CAP], *group[NATIVE_SERVICE_CAP];
    int params[NATIVE_SERVICE_CAP];
    const char *image[NATIVE_SERVICE_CAP];
    const char *saved[NATIVE_SERVICE_CAP];
    long start[NATIVE_SERVICE_CAP];
    const char *readFail[NATIVE_SERVICE_CAP];
    const char *instances[6];
    const char *instanceService[6];
    const char *filterPath, *filterName, *filterData;
    const char *groupOrder;
    unsigned long groupOrderSize;
    unsigned long filterSize;
    const char *enumFail, *serviceFail;
    int nextFailAt;
    int at;
    const Image *files[3];
    const char *fileNames[3];
    Modules modules;
    const char *fsVolume;
    int closes, opens;
} NativeWorld;

static void nativeInit(NativeWorld *w);
static void nativeOpsOf(HcNative *ops, NativeWorld *w);
static int copyFileSystem(const char *volumeName, char *service, unsigned size);

static int stockNtfs(void *context, char *service, unsigned size)
{
    (void)context;
    return copyFileSystem("NTFS", service, size);
}

static int testNativeMissing(const Image *driver, HcModuleFileRead read, void *context, char *missing)
{
    HcNative ops;
    NativeWorld w;
    nativeInit(&w);
    w.names[0] = "Ntfs";
    w.start[0] = 3;
    nativeOpsOf(&ops, &w);
    ops.loaded.context = context;
    ops.loaded.read = read;
    ops.loaded.fileSystem = stockNtfs;
    return HcNativeMissingLoaded(driver->bytes, driver->size, NULL, &ops, missing);
}

static int missingOf(const Image *driver, Modules *m, char *missing)
{
    return testNativeMissing(driver, moduleRead, m, missing);
}

static void nativeImages(void)
{
    static const char *const system[] = {"NdisAllocateMemory", "NdisMRegisterMiniport", "NdisReadConfiguration"};
    static const char *const kernel[] = {"KeNothing", "KeOther"};
    static const char *const wanted[] = {"NdisMRegisterMiniport", "NdisAllocateMemory"};
    static const char *const xp[] = {"NdisMRegisterMiniport", "NdisGetVersion"};
    static const char *const lower[] = {"ndisAllocateMemory"};
    static const unsigned long inRange[] = {5}, outOfRange[] = {9}, zero[] = {6};
    Image ndis, ntos, driver;
    Modules m;
    NameWalk walk;
    char missing[HC_NATIVE_MISSING_CAP];
    int i;

    buildExporter(&ndis, system, 3, 5, 4, -1, -1, NULL);
    buildExporter(&ntos, kernel, 2, 1, 2, -1, -1, NULL);
    memset(&m, 0, sizeof(m));
    m.names[0] = "ndis.sys"; m.images[0] = &ndis;
    m.names[1] = "ntoskrnl.exe"; m.images[1] = &ntos;

    /* The walk: every module's names and ordinals, through either table. */
    for (i = 0; i < 2; ++i) {
        buildImporter(&driver, xp, 2, inRange, 1, i, "ntoskrnl.exe");
        memset(&walk, 0, sizeof(walk));
        CHECK(HcWalkImportedNames(driver.bytes, driver.size, nameVisit, &walk) == 1);
        CHECK(walk.n == 4);
        CHECK(!strcmp(walk.modules[0], "NDIS.SYS") && walk.names[0] && !strcmp(walk.names[0], "NdisMRegisterMiniport"));
        CHECK(walk.names[1] && !strcmp(walk.names[1], "NdisGetVersion"));
        CHECK(walk.names[2] == NULL && walk.ordinals[2] == 5);
        CHECK(!strcmp(walk.modules[3], "ntoskrnl.exe") && walk.names[3] && !strcmp(walk.names[3], "KeNothing"));
        free((void *)walk.names[0]); free((void *)walk.names[1]); free((void *)walk.names[3]);
    }
    /* Every name and ordinal the system exports: it loads. */
    buildImporter(&driver, wanted, 2, inRange, 1, 1, "ntoskrnl.exe");
    m.reads = 0;
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_LOADS);
    CHECK(missing[0] == 0);
    CHECK(m.reads == 2);                                    /* only imported boot images are read */
    /* A 5.1 name 2000 RTM lacks: the first one is named, through either table. */
    for (i = 0; i < 2; ++i) {
        buildImporter(&driver, xp, 2, NULL, 0, i, "ntoskrnl.exe");
        CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
        CHECK(!strcmp(missing, "NdisGetVersion in NDIS.SYS"));
    }
    /* The loader binds names by exact case. */
    buildImporter(&driver, lower, 1, NULL, 0, 1, "ntoskrnl.exe");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "ndisAllocateMemory in NDIS.SYS"));
    /* Ordinals: past the table, a hole, inside with an address. */
    buildImporter(&driver, NULL, 0, outOfRange, 1, 1, "ntoskrnl.exe");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "ordinal 9 in NDIS.SYS"));
    buildImporter(&driver, NULL, 0, inRange, 1, 1, "ntoskrnl.exe");
    buildExporter(&ndis, system, 3, 5, 4, 0, -1, NULL);
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "ordinal 5 in NDIS.SYS"));
    buildImporter(&driver, NULL, 0, zero, 1, 1, "ntoskrnl.exe");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_LOADS);
    /* A name whose function has no address is missing. */
    buildImporter(&driver, wanted + 1, 1, NULL, 0, 1, "ntoskrnl.exe");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "NdisAllocateMemory in NDIS.SYS"));
    /* A name pointing past the function table cannot be read. */
    buildExporter(&ndis, system, 3, 5, 4, -1, -1, NULL);
    put16(ndis.bytes + 0x2C0, 7);
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    /* Every module, not NDIS.SYS alone: a kernel name, or a module the system lacks. */
    buildExporter(&ndis, system, 3, 5, 4, -1, -1, NULL);
    buildExporter(&ntos, kernel + 1, 1, 1, 1, -1, -1, NULL);
    buildImporter(&driver, wanted, 2, NULL, 0, 1, "ntoskrnl.exe");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "KeNothing in ntoskrnl.exe"));
    buildImporter(&driver, wanted, 2, NULL, 0, 1, "wdfldr.sys");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "wdfldr.sys is not there"));
    m.unreadable = "ntoskrnl.exe";
    buildImporter(&driver, wanted, 2, NULL, 0, 1, "ntoskrnl.exe");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    m.unreadable = NULL;
    /* Forwarders are followed into their module by name. */
    buildExporter(&ntos, kernel, 2, 1, 2, -1, -1, NULL);
    buildExporter(&ndis, system, 3, 5, 4, -1, 1, "NTOSKRNL.KeOther");
    buildImporter(&driver, wanted, 2, NULL, 0, 1, "ntoskrnl.exe");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_LOADS);
    buildExporter(&ndis, system, 3, 5, 4, -1, 1, "NTOSKRNL.KeAbsent");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
    CHECK(hcSame(missing, "KeAbsent in ntoskrnl.exe"));
    buildExporter(&ndis, system, 3, 5, 4, -1, 1, "NDIS.NdisMRegisterMiniport");   /* a loop */
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    buildExporter(&ndis, system, 3, 5, 4, -1, 1, "nodot");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    buildExporter(&ndis, system, 3, 5, 4, -1, 1, "WDFLDR.WdfVersionBind");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    /* Images that cannot be read never pass. */
    buildExporter(&ndis, system, 3, 5, 4, -1, -1, NULL);
    {
        static const char *none[] = {"ndis.sys"};
        Image plain;
        build(&plain, none, 1);                             /* ndis.sys with no lookup table */
        CHECK(missingOf(&plain, &m, missing) == HC_NATIVE_UNREADABLE);
        build(&plain, NULL, 0);
        CHECK(missingOf(&plain, &m, missing) == HC_NATIVE_LOADS);
        put32(plain.bytes + 0x98 + 108, 0);                 /* an import directory with no size */
        CHECK(missingOf(&plain, &m, missing) == HC_NATIVE_UNREADABLE);
    }
    buildImporter(&driver, wanted, 2, NULL, 0, 1, "ntoskrnl.exe");
    driver.bytes[0] = 'X';
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    buildImporter(&driver, wanted, 2, NULL, 0, 1, "ntoskrnl.exe");
    put32(driver.bytes + 0x300, 0x5000);                    /* a name entry outside every section */
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    buildImporter(&driver, wanted, 2, NULL, 0, 1, "ntoskrnl.exe");
    {
        Image noExports;
        buildExporter(&noExports, NULL, 0, 1, 0, -1, -1, NULL);
        put32(noExports.bytes + 0x98 + 96, 0);
        put32(noExports.bytes + 0x98 + 100, 0);
        m.images[0] = &noExports;
        CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
        CHECK(!strcmp(missing, "NdisMRegisterMiniport in NDIS.SYS"));
    }
    m.images[0] = &ndis;
    put32(ndis.bytes + 0x200 + 32, 0x7000);                 /* name pointers outside every section */
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    buildExporter(&ndis, system, 3, 5, 4, -1, -1, NULL);
    put32(ndis.bytes + 0x200 + 28, 0xFFFFFFF0UL);            /* an address table that wraps */
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
}

/* Add up to four imports in the unused space at the end of .edata. */
static void addDependencies(Image *im, const char *const *modules, unsigned count, const char *name)
{
    unsigned char *b = im->bytes + 0x580;
    unsigned i;
    memset(b, 0, 100);
    put32(im->bytes + 0x98 + 104, 0x3380);
    put32(im->bytes + 0x98 + 108, (count + 1) * 20);
    strcpy((char *)b + 0x72, name);
    for (i = 0; i < count; ++i) {
        put32(b + i * 20 + 12, 0x3430 + i * 32);
        put32(b + i * 20 + 16, 0x33e8);
        strcpy((char *)b + 0xb0 + i * 32, modules[i]);
    }
    put32(b + 0x68, 0x33f0);
}

static void addDependency(Image *im, const char *first, const char *second, const char *name)
{
    const char *modules[2];
    modules[0] = first;
    modules[1] = second;
    addDependencies(im, modules, second ? 2 : 1, name);
}

typedef struct {
    const char *name;
    int inDrivers;
    const Image *image;
} NativeDependencyFile;

static int dependencyFileRead(void *context, const char *name, int inDrivers,
                              unsigned char **data, unsigned long *size)
{
    const NativeDependencyFile *file = (const NativeDependencyFile *)context;
    for (; file->name; ++file) {
        if (file->inDrivers != inDrivers || !hcSame(file->name, name)) continue;
        *data = (unsigned char *)malloc(file->image->size);
        if (!*data) return -1;
        memcpy(*data, file->image->bytes, file->image->size);
        *size = file->image->size;
        return 1;
    }
    return 0;
}

typedef struct {
    const char *path;
    unsigned initOrder;
} SnapshotImage;

typedef struct {
    const SnapshotImage *images;
    unsigned count, nextCalls, identityCalls;
    int readError, identity;
    const NativeDependencyFile *files;
    const char *fsVolume;
    int fsError;
} FakeLoaded;

enum { RTM_BOOT_FS = 8 };

static const SnapshotImage rtmImages[] = {
    {"\\WINNT\\System32\\ntoskrnl.exe", 0},
    {"\\WINNT\\System32\\hal.dll", 0},
    {"\\WINNT\\System32\\BOOTVID.DLL", 0},
    {"pci.sys", 0},
    {"\\WINNT\\System32\\DRIVERS\\PCIIDEX.SYS", 0},
    {"MountMgr.sys", 0},
    {"Diskperf.sys", 0},
    {"KSecDD.sys", 0},
    {"Ntfs.sys", 0},
    {"NDIS.sys", 0},
    {"Mup.sys", 0},
    {"\\SystemRoot\\System32\\DRIVERS\\USBD.SYS", 0},
    {"\\WINNT\\system32\\ntdll.dll", 73}
};

static int loadedNext(void *context, unsigned index, HcLoadedImage *image)
{
    FakeLoaded *loaded = (FakeLoaded *)context;
    const SnapshotImage *entry;
    const char *last;
    ++loaded->nextCalls;
    if (index >= loaded->count) return loaded->readError ? -1 : 0;
    entry = &loaded->images[index];
    last = strrchr(entry->path, '\\');
    image->index = index;
    image->initOrder = entry->initOrder;
    image->path = entry->path;
    strcpy(image->file, last ? last + 1 : entry->path);
    return 1;
}

static int loadedFile(void *context, const char *name, int folder,
                      unsigned char **data, unsigned long *size)
{
    FakeLoaded *loaded = (FakeLoaded *)context;
    return dependencyFileRead((void *)loaded->files, name, folder, data, size);
}

static int loadedIdentity(void *context, const char *path, const char *expected)
{
    FakeLoaded *loaded = (FakeLoaded *)context;
    ++loaded->identityCalls;
    if (loaded->identity < 0) return -1;
    return loaded->identity && hcSame(expected, "C:\\WINNT\\System32\\Drivers") &&
           (hcSame(path, "C:\\WINNT~1\\System32\\Drivers") ||
            hcSame(path, "C:\\WINNT\\System32\\Drivers\\..\\Drivers"));
}

static void fileSystemServices(void)
{
    const char *name;

    name = hcFileSystemService("NTFS");
    CHECK(name && !strcmp(name, "Ntfs"));
    name = hcFileSystemService("FAT");
    CHECK(name && !strcmp(name, "Fastfat"));
    name = hcFileSystemService("FAT32");
    CHECK(name && !strcmp(name, "Fastfat"));
    name = hcFileSystemService("ntfs");
    CHECK(name && !strcmp(name, "Ntfs"));
    CHECK(hcFileSystemService("exFAT") == NULL);
}

static int copyFileSystem(const char *volumeName, char *service, unsigned size)
{
    const char *name = hcFileSystemService(volumeName);
    if (!name) return 0;
    if (strlen(name) >= size) return -1;
    strcpy(service, name);
    return 1;
}

static int loadedFileSystem(void *context, char *service, unsigned size)
{
    FakeLoaded *loaded = (FakeLoaded *)context;
    if (loaded->fsError) return -1;
    return copyFileSystem(loaded->fsVolume, service, size);
}

static void setLoaded(HcNative *ops, FakeLoaded *list)
{
    ops->loaded.context = list;
    ops->loaded.next = loadedNext;
    ops->loaded.read = loadedFile;
    ops->loaded.windows = "C:\\WINNT";
    ops->loaded.system = "C:\\WINNT\\System32";
    ops->loaded.sameDirectory = loadedIdentity;
    ops->loaded.fileSystem = loadedFileSystem;
}

static int bindLoaded(HcNative *ops, const Image *driver, char *missing)
{
    return HcNativeMissingLoaded(driver->bytes, driver->size, NULL, ops, missing);
}

static void nativeLoaded(void)
{
    static const char *const names[] = {"Bind"};
    static const char *const other[] = {"Other"};
    static const char *const literal[] = {"#2"};
    Image driver, kernel, hal, system, drivers, parent, child;
    SnapshotImage images[HC_NATIVE_LOADED_CAP + 1] = {
        {"\\WINNT\\System32\\ntoskrnl.exe", 0},
        {"\\WINNT\\System32\\hal.dll", 0},
        {"Ntfs.sys", 0},
        {"\\WINNT\\System32\\dep.sys", 0},
        {"\\WINNT\\System32\\dep.dll", 0}
    };
    NativeDependencyFile files[] = {
        {"ntoskrnl.exe", 0, &kernel},
        {"hal.dll",      0, &hal},
        {"dep.sys",      0, &system},
        {"dep.dll",      0, &drivers},
        {"dep.sys",      1, &parent},
        {"dep.dll",      1, &child},
        {NULL,           0, NULL}
    };
    FakeLoaded list = {images, 5, 0, 0, 0, 0, files, "NTFS", 0};
    HcNative ops;
    NativeWorld w;
    char missing[HC_NATIVE_MISSING_CAP];
    unsigned i;

    nativeInit(&w);
    w.names[0] = "Ntfs";
    w.start[0] = 3;
    nativeOpsOf(&ops, &w);
    setLoaded(&ops, &list);
    buildExporter(&kernel, names, 1, 1, 1, -1, 0, "DEP.Bind");
    buildExporter(&hal, names, 1, 1, 1, -1, -1, NULL);
    buildExporter(&drivers, names, 1, 1, 1, -1, -1, NULL);
    buildExporter(&parent, other, 1, 1, 1, -1, -1, NULL);
    buildExporter(&child, names, 1, 1, 1, -1, -1, NULL);

    /* Priming the later boot image leaves the first one in lookup order.
     * The boot image's own imports are already resolved. */
    buildExporter(&system, other, 1, 1, 1, -1, -1, NULL);
    addDependency(&system, "absent.sys", NULL, "Bind");
    buildExporter(&driver, NULL, 0, 1, 0, -1, -1, NULL);
    addDependency(&driver, "dep.dll", "ntoskrnl.exe", "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "Bind in dep.sys"));
    list.count = 4;
    buildExporter(&system, names, 1, 1, 1, -1, -1, NULL);
    addDependency(&system, "absent.sys", NULL, "Bind");
    addDependency(&driver, "ntoskrnl.exe", NULL, "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);

    /* Only a post-boot DEP.SYS is present. A forwarder cannot use it. */
    images[3].path = "\\SystemRoot\\System32\\dep.sys";
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    addDependency(&driver, "dep.sys", NULL, "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    parent = system;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    buildExporter(&system, names, 1, 1, 1, -1, -1, NULL);
    parent = system;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);

    /* Both parents import DEP.DLL, whose two copies export different names. */
    addDependency(&parent, "dep.dll", NULL, "Bind");
    system = parent;
    buildExporter(&drivers, other, 1, 1, 1, -1, -1, NULL);
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    images[3].path = "\\SystemRoot\\System32\\Drivers\\dep.sys";
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);
    buildExporter(&drivers, names, 1, 1, 1, -1, -1, NULL);
    buildExporter(&parent, names, 1, 1, 1, -1, -1, NULL);
    buildExporter(&system, other, 1, 1, 1, -1, -1, NULL);
    images[3].path = "C:\\Other\\dep.sys";
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);

    /* Without a matching snapshot entry, only the importer-side copy
     * matters. A newly bound dependency can satisfy a later forwarder. */
    list.count = 3;
    addDependency(&driver, "dep.sys", "ntoskrnl.exe", "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);
    files[4].name = "wrong.sys";
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    addDependency(&driver, "dep.sys", NULL, "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "dep.sys is not there"));
    files[4].name = "dep.sys";

    /* A post-boot DEP.SYS could precede the DEP.DLL appended by the walk. */
    addDependency(&driver, "DEP.DLL", "ntoskrnl.exe", "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);
    images[3].path = "\\SystemRoot\\System32\\Drivers\\dep.sys";
    buildExporter(&parent, other, 1, 1, 1, -1, -1, NULL);
    list.count = 4;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    list.count = 3;

    /* DEP.SYS starts first and imports DEP.DLL. The child is inserted
     * first, so the forwarder must bind the child. */
    buildExporter(&parent, other, 1, 1, 1, -1, -1, NULL);
    buildExporter(&kernel, other, 1, 1, 1, -1, 0, "DEP.Bind");
    addDependency(&parent, "dep.dll", NULL, "Bind");
    addDependency(&driver, "dep.sys", "ntoskrnl.exe", "Other");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);
    addDependency(&child, "dep.sys", NULL, "Other");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    buildExporter(&child, names, 1, 1, 1, -1, -1, NULL);

    /* A cached failed child also prevents its parent from binding. */
    {
        HcNativeGraph *graph = (HcNativeGraph *)calloc(1, sizeof(*graph));
        CHECK(graph != NULL);
        if (graph) {
            graph->loaded = &ops.loaded;
            graph->missing = missing;
            missing[0] = 0;
            addDependency(&child, "absent.sys", NULL, "Bind");
            addDependency(&driver, "dep.dll", "dep.sys", "Bind");
            CHECK(hcNativeEnumerate(graph, &ops) == 1);
            CHECK(hcNativeWalk(graph, driver.bytes, driver.size, NULL, 1, 0) == HC_NATIVE_MISSING);
            CHECK(graph->missingCount == 1);
            CHECK(graph->orderCount == 3);
            CHECK(!strcmp(missing, "dep.dll: absent.sys is not there"));
            for (i = 0; i < graph->count; ++i) free(graph->files[i].data);
            free(graph);
        }
        buildExporter(&child, names, 1, 1, 1, -1, -1, NULL);
    }

    images[3].path = "\\??\\C:\\WINNT~1\\System32\\Drivers\\dep.dll";
    list.count = 4;
    list.identity = 1;
    list.identityCalls = 0;
    CHECK(hcNativeFolder(&ops.loaded, images[3].path) == 1);
    CHECK(list.identityCalls == 2);
    ops.loaded.windows = "C:\\WINNT~1\\";
    ops.loaded.system = "C:\\WINNT\\System32\\";
    list.identityCalls = 0;
    CHECK(hcNativeFolder(&ops.loaded, "\\SystemRoot\\System32\\Drivers\\dep.dll") == 1);
    CHECK(list.identityCalls == 2);
    ops.loaded.windows = "C:\\WINNT";
    ops.loaded.system = "C:\\WINNT\\System32";
    addDependency(&driver, "dep.dll", NULL, "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);
    list.identity = 0;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    list.identity = -1;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    images[3].path = "\\WINNT~1\\System32\\Drivers\\dep.dll";
    list.identity = 1;
    list.identityCalls = 0;
    CHECK(hcNativeFolder(&ops.loaded, images[3].path) == 1);
    CHECK(list.identityCalls == 2);
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);
    list.identity = 0;
    CHECK(hcNativeFolder(&ops.loaded, images[3].path) == 2);
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    list.identity = -1;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    list.identity = 1;
    ops.loaded.system = "\\WINNT\\System32";
    CHECK(hcNativeFolder(&ops.loaded, images[3].path) == -1);
    ops.loaded.system = "C:\\WINNT\\System32";
    list.identity = 0;

    images[3].path = "\\WINNT\\System32\\dep.sys";
    buildExporter(&kernel, names, 1, 1, 1, -1, 0, "DEP.#2");
    addDependency(&driver, "ntoskrnl.exe", NULL, "Bind");
    buildExporter(&system, NULL, 0, 2, 1, -1, -1, NULL);
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "#2 in dep.sys"));
    buildExporter(&system, literal, 1, 1, 1, -1, -1, NULL);
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);

    images[3].path = "\\WINNT\\System32\\d\xC4p.sys";
    addDependency(&driver, "d\xE4p.sys", NULL, "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    addDependency(&driver, "dep.sys", NULL, "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    addDependency(&driver, "x\xE4p.sys", NULL, "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_MISSING);
    images[3].path = "\\Device\\HarddiskVolume1\\Drivers\\dep.sys";
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);

    list.count = 3;
    list.readError = 1;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    list.readError = 0;
    list.count = 1;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    list.count = 3;
    images[1].initOrder = 1;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
    images[1].initOrder = 0;
    images[0].path = "\\WINNT\\System32\\Drivers\\ntoskrnl.exe";
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);

    images[0] = rtmImages[0];
    images[3] = rtmImages[sizeof(rtmImages) / sizeof(rtmImages[0]) - 1];
    list.count = 5;
    addDependency(&driver, "hal.dll", NULL, "Bind");
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);

    for (i = 4; i <= HC_NATIVE_LOADED_CAP; ++i) images[i] = images[3];
    list.count = HC_NATIVE_LOADED_CAP;
    list.nextCalls = 0;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_LOADS);
    CHECK(list.nextCalls == HC_NATIVE_LOADED_CAP + 1);
    ++list.count;
    CHECK(bindLoaded(&ops, &driver, missing) == HC_NATIVE_UNREADABLE);
}

_Static_assert(HC_MODULE_LOAD_ORDER_OFFSET == 0x14, "LoadOrderIndex offset");
_Static_assert(HC_MODULE_INIT_OFFSET == 0x16, "InitOrderIndex offset");
_Static_assert(HC_MODULE_LOAD_COUNT_OFFSET == 0x18, "LoadCount offset");
_Static_assert(HC_MODULE_NAME_OFFSET == 0x1A, "OffsetToFileName offset");
_Static_assert(HC_MODULE_PATH_OFFSET == 0x1C, "FullPathName offset");
_Static_assert(HC_MODULE_ENTRY_SIZE == 0x11C, "module entry size");

/* Build the class 11 entries independently of the parser's offsets. */
static void nativeModuleListLayout(void)
{
    static const struct {
        const char *path, *file;
        unsigned init, loads, nameOffset;
    } entries[] = {
        {"\\WINNT\\System32\\ntoskrnl.exe", "ntoskrnl.exe", 0, 1, 16},
        {"\\WINNT\\System32\\hal.dll", "hal.dll", 0, 1, 16},
        {"NDIS.sys", "NDIS.sys", 0, 12, 0},
        {"\\WINNT\\system32\\ntdll.dll", "ntdll.dll", 73, 1, 16}
    };
    unsigned char buffer[4 + 4 * 0x11C] = {0};
    unsigned long count = 0;
    unsigned i;
    HcLoadedImage image = {0};

    put32(buffer, 4);
    for (i = 0; i < 4; ++i) {
        unsigned char *entry = buffer + 4 + i * 0x11C;
        put16(entry + 0x14, i);
        put16(entry + 0x16, entries[i].init);
        put16(entry + 0x18, entries[i].loads);
        put16(entry + 0x1A, entries[i].nameOffset);
        strcpy((char *)entry + 0x1C, entries[i].path);
    }
    CHECK(HcParseModuleList(buffer, sizeof(buffer), sizeof(buffer), &count) == 1);
    CHECK(count == 4);
    for (i = 0; i < 3; ++i) {
        CHECK(HcModuleListEntry(buffer, count, i, &image) == 1);
        CHECK(image.index == i && image.initOrder == 0);
        CHECK(image.path && !strcmp(image.path, entries[i].path));
        CHECK(!strcmp(image.file, entries[i].file));
    }
    CHECK(HcModuleListEntry(buffer, count, 3, &image) == 1);
    CHECK(image.index == 3 && image.initOrder == 73);
    CHECK(!image.path && !image.file[0]);
}

static void nativeModuleList(void)
{
    static const char *const files[] = {"ntoskrnl.exe", "hal.dll", "ndis.sys"};
    static const char prefix[] = "\\SystemRoot\\System32\\";
    unsigned char buffer[4 + 3 * 0x11C] = {0};
    unsigned char *entry = buffer + 4;
    unsigned long count = 0;
    unsigned i;
    HcLoadedImage image;

    put32(buffer, 3);
    for (i = 0; i < 3; ++i) {
        unsigned char *slot = entry + i * 0x11C;
        put16(slot + 0x14, i);
        put16(slot + 0x18, 1);
        put16(slot + 0x1A, sizeof(prefix) - 1);
        memcpy(slot + 0x1C, prefix, sizeof(prefix) - 1);
        strcpy((char *)slot + 0x1C + sizeof(prefix) - 1, files[i]);
    }
    CHECK(HcParseModuleList(buffer, sizeof(buffer), sizeof(buffer), &count) == 1);
    CHECK(count == 3);
    for (i = 0; i < 3; ++i) {
        CHECK(HcModuleListEntry(buffer, count, i, &image) == 1);
        CHECK(image.index == i && image.initOrder == 0);
        CHECK(image.path == (const char *)entry + i * 0x11C + 0x1C);
        CHECK(!strcmp(image.file, files[i]));
    }
    CHECK(HcModuleListEntry(buffer, count, 3, &image) == 0);
    CHECK(HcParseModuleList(buffer, sizeof(buffer), 0, &count) == -1);
    CHECK(HcParseModuleList(buffer, sizeof(buffer), sizeof(buffer) + 1, &count) == -1);
    CHECK(HcParseModuleList(buffer, sizeof(buffer), 3, &count) == -1);
    CHECK(HcParseModuleList(buffer, sizeof(buffer), sizeof(buffer) - 1, &count) == -1);

    put16(entry + 2 * 0x11C + 0x16, 73);
    CHECK(HcModuleListEntry(buffer, count, 2, &image) == 1);
    CHECK(image.index == 2 && image.initOrder == 73);
    put16(entry + 0x1A, 0);
    CHECK(HcModuleListEntry(buffer, count, 0, &image) == -1);
    put16(entry + 0x1A, sizeof(prefix) - 1 + (unsigned)strlen(files[0]));
    CHECK(HcModuleListEntry(buffer, count, 0, &image) == -1);
    entry[0x1C] = 0;
    put16(entry + 0x1A, 0);
    CHECK(HcModuleListEntry(buffer, count, 0, &image) == -1);
    memset(entry + 0x1C, 'x', 256);
    CHECK(HcModuleListEntry(buffer, count, 0, &image) == -1);
}

static void nativeModuleFolders(void)
{
    static const struct { const char *path; int folder; } cases[] = {
        {"\\SystemRoot\\System32\\ntoskrnl.exe", 0},
        {"\\WINNT\\System32\\ntkrnlpa.exe", 0},
        {"\\WINNT\\System32\\Drivers\\pciidex.sys", 1},
        {"\\Other\\System32\\Drivers\\pciidex.sys", 2},
        {"\\SystemRoot\\System32\\Drivers\\ndis.sys", 1},
        {"\\??\\C:\\WINNT\\System32\\Drivers\\x.sys", 1},
        {"C:\\winnt\\system32\\HAL.DLL", 0},
        {"C:\\drivers\\x.sys", 2},
        {"\\SystemRoot\\System32\\Drivers\\Sub\\x.sys", 2},
        {"\\SystemRoot\\System32X\\a.sys", 2},
        {"\\??\\", 2},
        {"\\SystemRoot\\", 2},
        {"\\S", 2},
        {"", 2}
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        CHECK(HcModuleFolder(cases[i].path, "C:\\WINNT", "C:\\WINNT\\System32") == cases[i].folder);
    CHECK(HcModuleFolder("\\SystemRoot\\System32\\Drivers\\x.sys", "C:\\", "C:\\System32") == 1);
    CHECK(HcModuleFolder("\\System32\\Drivers\\x.sys", "C:\\", "C:\\System32") == 1);
    CHECK(HcModuleFolder("\\SystemRoot\\System32\\Drivers\\x.sys",
                         "C:\\WINNT", "C:\\WINNT\\System32\\") == 1);
    CHECK(HcModuleFolder("\\WINNT\\System32\\hal.dll", "C:\\WINNT", "C:\\WINNT\\System32\\") == 0);
}

typedef struct {
    unsigned count, reads;
    int chain;
} DependencyTree;

static int treeRead(void *context, const char *name, int importerInDrivers,
                      unsigned char **data, unsigned long *size)
{
    static const char *const names[] = {"Bind"};
    DependencyTree *tree = (DependencyTree *)context;
    char first[16], second[16];
    Image im;
    unsigned index, left;
    (void)importerInDrivers;
    if (!hcSame(name, "ntoskrnl.exe") && !hcSame(name, "hal.dll")) {
        if (hcSame(name, "NDIS.SYS")) index = 1;
        else if (sscanf(name, "dep%u.sys", &index) != 1 || index > tree->count) return 0;
        ++tree->reads;
        buildExporter(&im, names, 1, 1, 1, -1, -1, NULL);
        left = tree->chain ? index + 1 : index * 2;
        if (left <= tree->count) {
            sprintf(first, "dep%u.sys", left);
            sprintf(second, "dep%u.sys", left + 1);
            addDependency(&im, first, !tree->chain && left < tree->count ? second : NULL, "Bind");
        }
    } else {
        static const char *const kernel[] = {"KeNothing"};
        buildExporter(&im, kernel, 1, 1, 1, -1, -1, NULL);
    }
    *size = im.size;
    *data = (unsigned char *)malloc(im.size);
    if (!*data) return -1;
    memcpy(*data, im.bytes, im.size);
    return 1;
}

static void nativeDependencies(void)
{
    static const char *const names[] = {"Bind"};
    static const char *const kernel[] = {"KeNothing"};
    Image driver, ndis, ntos, dep, shared;
    Modules m;
    DependencyTree tree;
    char missing[HC_NATIVE_MISSING_CAP];
    memset(&m, 0, sizeof(m));
    m.names[0] = "ndis.sys"; m.images[0] = &ndis;
    m.names[1] = "ntoskrnl.exe"; m.images[1] = &ntos;
    m.names[2] = "dep.sys"; m.images[2] = &dep;
    buildImporter(&driver, names, 1, NULL, 0, 1, "ntoskrnl.exe");
    buildExporter(&ntos, kernel, 1, 1, 1, -1, -1, NULL);
    buildExporter(&ndis, names, 1, 1, 1, -1, -1, NULL);
    addDependency(&ndis, "DEP.SYS", NULL, "Bind");
    buildExporter(&dep, names, 1, 1, 1, -1, -1, NULL);
    addDependency(&dep, "NTOSKRNL.EXE", NULL, "Absent");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_MISSING);
    CHECK(!strcmp(missing, "DEP.SYS: Absent in NTOSKRNL.EXE"));
    m.unreadable = "ntoskrnl.exe";
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    m.unreadable = "DEP.SYS";
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    m.unreadable = NULL;

    /* Two importers share the same resolved dependency in a diamond. */
    m.names[3] = "leaf.sys"; m.images[3] = &shared;
    buildExporter(&shared, names, 1, 1, 1, -1, -1, NULL);
    addDependency(&ndis, "DEP.SYS", "LEAF.SYS", "Bind");
    addDependency(&dep, "leaf.sys", NULL, "Bind");
    m.reads = 0;
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_LOADS);
    CHECK(m.reads == 4);

    addDependency(&dep, "ndis.sys", NULL, "Bind");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);

    m.names[0] = "a.sys";
    m.names[2] = "b.sys";
    strcpy((char *)driver.bytes + 0x280, "a.sys");
    addDependency(&ndis, "b.sys", NULL, "Bind");
    addDependency(&dep, "a.sys", NULL, "Bind");
    CHECK(missingOf(&driver, &m, missing) == HC_NATIVE_UNREADABLE);
    strcpy((char *)driver.bytes + 0x280, "NDIS.SYS");

    tree.chain = 0;
    tree.count = HC_NATIVE_MODULE_CAP - 1;
    tree.reads = 0;
    CHECK(testNativeMissing(&driver, treeRead, &tree, missing) == HC_NATIVE_LOADS);
    CHECK(tree.reads == tree.count);
    tree.count = HC_NATIVE_MODULE_CAP + 1;
    tree.reads = 0;
    CHECK(testNativeMissing(&driver, treeRead, &tree, missing) == HC_NATIVE_UNREADABLE);
    CHECK(tree.reads == HC_NATIVE_MODULE_CAP);
    tree.chain = 1;
    tree.count = HC_NATIVE_DEPTH_CAP + 1;
    tree.reads = 0;
    CHECK(testNativeMissing(&driver, treeRead, &tree, missing) == HC_NATIVE_UNREADABLE);
    CHECK(tree.reads == tree.count);
}

static void nativeInit(NativeWorld *w)
{
    memset(w, 0, sizeof(*w));
    w->nextFailAt = -1;
    w->at = -1;
    w->fsVolume = "NTFS";
}

static int nativeNext(void *context, unsigned index, char *name, int capacity)
{
    NativeWorld *w = (NativeWorld *)context;
    if (w->nextFailAt >= 0 && (int)index == w->nextFailAt) return -1;
    if (index >= NATIVE_SERVICE_CAP || !w->names[index]) return 0;
    snprintf(name, (size_t)capacity, "%s", w->names[index]);
    return 1;
}

static int nativeOpen(void *context, const char *name)
{
    NativeWorld *w = (NativeWorld *)context;
    int i;
    for (i = 0; i < NATIVE_SERVICE_CAP && w->names[i]; ++i)
        if (hcSame(w->names[i], name)) {
            w->at = i;
            if (w->open[i] < 0) return -1;
            ++w->opens;
            return 1;
        }
    return 0;
}

static int nativeParams(void *context)
{
    NativeWorld *w = (NativeWorld *)context;
    return w->params[w->at];
}

static int nativeString(void *context, int where, const char *name, char *value, int capacity)
{
    NativeWorld *w = (NativeWorld *)context;
    const char *v;
    if (w->readFail[w->at] && !strcmp(w->readFail[w->at], name)) return -1;
    if (!where) {
        CHECK(!strcmp(name, "ImagePath") || !strcmp(name, "Group"));
        v = !strcmp(name, "Group") ? w->group[w->at] : w->imagePath[w->at];
    }
    else {
        CHECK(w->params[w->at] == 1);
        v = !strcmp(name, "WkNdis51Image") ? w->image[w->at] :
            !strcmp(name, "WkNdis51OriginalImagePath") ? w->saved[w->at] : NULL;
    }
    if (!v) return 0;
    if ((int)strlen(v) >= capacity) return HC_STRING_LONG;
    strcpy(value, v);
    return 1;
}

static int nativeStartValue(void *context, unsigned long *value)
{
    NativeWorld *w = (NativeWorld *)context;
    if (w->start[w->at] == -1) return -1;
    if (w->start[w->at] == -2) return 0;
    *value = (unsigned long)w->start[w->at];
    return 1;
}

static void nativeClose(void *context)
{
    ++((NativeWorld *)context)->closes;
}

#define TEST_CLASS "{4D36E972-E325-11CE-BFC1-08002BE10318}"

/* The children of PATH under the fake Enum tree, in first-seen order. */
static int nativeSubkey(void *context, const char *path, unsigned index, char *name, int capacity)
{
    NativeWorld *w = (NativeWorld *)context;
    char seen[6][64];
    unsigned found = 0;
    size_t rootLength = strlen(HC_ENUM_ROOT);
    const char *rel;
    int i, j;
    if (w->enumFail && !strcmp(path, w->enumFail)) return -1;
    if (!strcmp(path, HC_CLASS_ROOT)) {
        if (index) return 0;
        snprintf(name, (size_t)capacity, "%s", TEST_CLASS);
        return 1;
    }
    if (strncmp(path, HC_ENUM_ROOT, rootLength)) return 0;
    rel = path + rootLength;
    if (*rel == '\\') ++rel;
    for (i = 0; i < 6 && w->instances[i]; ++i) {
        const char *s = w->instances[i], *end;
        char child[64];
        size_t n = strlen(rel);
        if (n && (strncmp(s, rel, n) || s[n] != '\\')) continue;
        s += n ? n + 1 : 0;
        end = strchr(s, '\\');
        n = end ? (size_t)(end - s) : strlen(s);
        if (n >= sizeof(seen[0]) || found >= 6) return -1;     /* past what this fake holds */
        memcpy(child, s, n);
        child[n] = 0;
        for (j = 0; j < (int)found; ++j) if (!strcmp(seen[j], child)) break;
        if (j < (int)found) continue;
        strcpy(seen[found], child);
        if (found++ == index) {
            snprintf(name, (size_t)capacity, "%s", child);
            return 1;
        }
    }
    return 0;
}

static int nativeEnumValue(void *context, const char *path, const char *name, char *value, int capacity)
{
    NativeWorld *w = (NativeWorld *)context;
    size_t rootLength = strlen(HC_ENUM_ROOT);
    int i;
    CHECK(!strcmp(name, "Service"));
    if (w->serviceFail && !strcmp(path, w->serviceFail)) return -1;
    for (i = 0; i < 6 && w->instances[i]; ++i)
        if (!strncmp(path, HC_ENUM_ROOT, rootLength) && !strcmp(path + rootLength + 1, w->instances[i])) {
            if (!w->instanceService[i]) return 0;
            snprintf(value, (size_t)capacity, "%s", w->instanceService[i]);
            return 1;
        }
    return 0;
}

static int nativeMulti(void *context, const char *path, const char *name, char **data, unsigned long *size)
{
    NativeWorld *w = (NativeWorld *)context;
    if (!strcmp(path, "System\\CurrentControlSet\\Control\\ServiceGroupOrder") &&
        !strcmp(name, "List") && w->groupOrder) {
        *size = w->groupOrderSize;
        *data = (char *)malloc(*size);
        if (!*data) return -1;
        memcpy(*data, w->groupOrder, *size);
        return 1;
    }
    if (!w->filterPath || strcmp(path, w->filterPath) || strcmp(name, w->filterName)) return 0;
    if (!w->filterData) return -1;
    *size = w->filterSize;
    *data = (char *)malloc(*size ? *size : 1);
    if (!*data) return -1;
    memcpy(*data, w->filterData, *size);
    return 1;
}

static unsigned char *nativeFile(void *context, const char *path, unsigned long *size)
{
    NativeWorld *w = (NativeWorld *)context;
    int i;
    for (i = 0; i < 3; ++i) {
        char full[HC_PATH_CAP];
        unsigned char *copy;
        if (!w->fileNames[i]) continue;
        snprintf(full, sizeof(full), "C:\\WINNT\\System32\\Drivers\\%s", w->fileNames[i]);
        if (strcmp(full, path)) continue;
        copy = (unsigned char *)malloc(w->files[i]->size);
        memcpy(copy, w->files[i]->bytes, w->files[i]->size);
        *size = w->files[i]->size;
        return copy;
    }
    return NULL;
}

static int nativeModuleRead(void *context, const char *name, int importerInDrivers,
                            unsigned char **data, unsigned long *size)
{
    return moduleRead(&((NativeWorld *)context)->modules, name, importerInDrivers, data, size);
}

static int nativeTestFileSystem(void *context, char *service, unsigned size)
{
    return copyFileSystem(((NativeWorld *)context)->fsVolume, service, size);
}

static void nativeOpsOf(HcNative *ops, NativeWorld *w)
{
    memset(ops, 0, sizeof(*ops));
    ops->context = w;
    ops->next = nativeNext;
    ops->openService = nativeOpen;
    ops->openParameters = nativeParams;
    ops->readString = nativeString;
    ops->start = nativeStartValue;
    ops->closeKeys = nativeClose;
    ops->subkey = nativeSubkey;
    ops->value = nativeEnumValue;
    ops->multiValue = nativeMulti;
    ops->readFile = nativeFile;
    ops->loaded.context = w;
    ops->loaded.next = kernelHalNtfsNext;
    ops->loaded.read = nativeModuleRead;
    ops->loaded.windows = "C:\\WINNT";
    ops->loaded.system = "C:\\WINNT\\System32";
    ops->loaded.fileSystem = nativeTestFileSystem;
}

static int runNative(NativeWorld *w, char *names, int namesCap, char *what, int whatCap)
{
    HcNative ops;
    int r;
    nativeOpsOf(&ops, w);
    r = HcNdis51Native(&ops, "C:\\WINNT\\System32\\Drivers", names, namesCap, what, whatCap);
    CHECK(w->closes == w->opens);                           /* every opened service key is closed */
    return r;
}

static int runNativeOne(NativeWorld *w, const char *service, char *names, char *what)
{
    HcNative ops;
    nativeOpsOf(&ops, w);
    names[0] = what[0] = 0;
    return HcNdis51NativeService(&ops, "C:\\WINNT\\System32\\Drivers", service, names, 512, what, 512);
}

/* The world of the Windows 2000 reading: a service not adopted, the XP
 * fixture adopted with its USB device installed, and an adopted 2000
 * driver with its PCI device. */
static void nativeWorld(NativeWorld *w, const Image *xpDriver, const Image *w2kDriver,
                        const Image *ndis, const Image *ntos)
{
    nativeInit(w);
    w->names[0] = "Tcpip";
    w->imagePath[0] = "System32\\DRIVERS\\tcpip.sys";
    w->params[0] = 1;
    w->start[0] = 1;
    w->names[1] = "WKWLTEST";
    w->imagePath[1] = "System32\\Drivers\\WKN51.SYS";
    w->params[1] = 1;
    w->image[1] = "wkwltest.sys";
    w->saved[1] = "System32\\DRIVERS\\wkwltest.sys";
    w->start[1] = 3;
    w->names[2] = "E100";
    w->imagePath[2] = "System32\\Drivers\\WKN51.SYS";
    w->params[2] = 1;
    w->image[2] = "e100.sys";
    w->saved[2] = "\\SystemRoot\\System32\\drivers\\e100.sys";
    w->start[2] = 3;
    w->names[3] = "Ntfs";
    w->start[3] = 3;
    w->instances[0] = "Root\\LEGACY_WKWLTEST\\0000";
    w->instanceService[0] = "WKWLTEST";
    w->instances[1] = "PCI\\VEN_8086&DEV_1229\\3&13c0b0c5&0&18";
    w->instanceService[1] = "E100";
    w->instances[2] = "USB\\VID_0525&PID_A4A2\\5&2a7c5ec7&0&1";
    w->instanceService[2] = "wkwltest";
    w->instances[3] = "USB\\ROOT_HUB\\4&1";
    w->files[0] = xpDriver; w->fileNames[0] = "wkwltest.sys";
    w->files[1] = w2kDriver; w->fileNames[1] = "e100.sys";
    w->modules.names[0] = "ndis.sys"; w->modules.images[0] = ndis;
    w->modules.names[1] = "ntoskrnl.exe"; w->modules.images[1] = ntos;
}

static void nativeNextStart(void)
{
    static const char *const names[] = {"Bind"};
    static const char *const imports[] = {"NDIS.SYS", "USBD.SYS", "ntoskrnl.exe", "hal.dll"};
    static const char groups[] = "NDIS Wrapper\0PNP_TDI\0NDIS\0";
    enum { KERNEL, HAL, NTFS_DRIVERS, NTFS_SYSTEM, ALT_DRIVERS, ALT_SYSTEM };
    Image driver, kernel, hal, boot, ndis, usbd, noBind;
    SnapshotImage images[sizeof(rtmImages) / sizeof(rtmImages[0]) + 1];
    NativeDependencyFile files[] = {
        {"ntoskrnl.exe", 0, &kernel},
        {"hal.dll",      0, &hal},
        {"Ntfs.sys",     1, &boot},
        {"Ntfs.sys",     0, &boot},
        {"FsAlt.sys",    1, &boot},
        {"FsAlt.sys",    0, &noBind},
        {"BOOTVID.DLL",  0, &boot},
        {"ndis.sys",     1, &ndis},
        {"usbd.sys",     1, &usbd},
        {"pci.sys",      1, &boot},
        {"pciidex.sys",  1, &boot},
        {"Fastfat.sys",  1, &boot},
        {"ntdll.dll",    0, &boot},
        {NULL,           0, NULL}
    };
    FakeLoaded list = {images, sizeof(rtmImages) / sizeof(rtmImages[0]), 0, 0, 0, 0, files, "NTFS", 0};
    NativeWorld w;
    HcNative ops;
    char namesOut[512] = "", what[512] = "";
    const char *drivers = "C:\\WINNT\\System32\\Drivers";
    int start;

    memcpy(images, rtmImages, sizeof(rtmImages));
    nativeInit(&w);
    w.names[0] = "Miniport";
    w.start[0] = 3;
    w.group[0] = "Ndis";
    w.imagePath[0] = "System32\\Drivers\\WKN51.SYS";
    w.params[0] = 1;
    w.image[0] = "mini.sys";
    w.saved[0] = "System32\\Drivers\\mini.sys";
    w.instances[0] = "PCI\\CARD\\0000";
    w.instanceService[0] = "Miniport";
    w.fileNames[0] = "mini.sys";
    w.files[0] = &driver;
    w.names[1] = "NDIS";
    w.start[1] = 0;
    w.names[2] = "PCI";
    w.start[2] = 0;
    w.imagePath[2] = "System32\\DRIVERS\\pci.sys";
    w.names[3] = "USBD";
    w.start[3] = 1;
    w.group[3] = "ndis wrapper";
    w.imagePath[3] = "\\SystemRoot\\System32\\Drivers\\usbd.sys";
    w.names[4] = "MountMgr";
    w.names[5] = "Diskperf";
    w.names[6] = "KSecDD";
    w.names[7] = "Mup";
    w.names[8] = "NTFS";
    w.start[8] = 3;
    w.groupOrder = groups;
    w.groupOrderSize = sizeof(groups);
    nativeOpsOf(&ops, &w);
    setLoaded(&ops, &list);
    buildExporter(&driver, NULL, 0, 1, 0, -1, -1, NULL);
    buildExporter(&kernel, names, 1, 1, 1, -1, -1, NULL);
    buildExporter(&hal, names, 1, 1, 1, -1, -1, NULL);
    buildExporter(&boot, names, 1, 1, 1, -1, -1, NULL);
    buildExporter(&ndis, names, 1, 1, 1, -1, -1, NULL);
    buildExporter(&usbd, names, 1, 1, 1, -1, -1, NULL);
    addDependency(&kernel, "absent.sys", NULL, "Bind");
    addDependency(&ndis, "absent.sys", NULL, "Bind");
    addDependencies(&driver, imports, 4, "Bind");

#define NEXT_START() HcNdis51NativeService(&ops, drivers, "Miniport", namesOut, sizeof(namesOut), what, sizeof(what))
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    CHECK(!namesOut[0] && !what[0]);
    CHECK(list.nextCalls == list.count + 1);

    addDependency(&driver, "Ntfs.sys", NULL, "Bind");
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    w.names[8] = NULL;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.names[8] = "NTFS";
    w.imagePath[8] = "System32\\Drivers\\other.sys";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.imagePath[8] = "System32\\Drivers\\NTFS.sys";
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    w.imagePath[8] = "\\SystemRoot\\System32\\Drivers\\Ntfs.sys";
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    w.imagePath[8] = "System32\\Drivers\\..\\Drivers\\Ntfs.sys";
    list.identity = 1;
    list.identityCalls = 0;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    CHECK(list.identityCalls == 0);
    list.identity = 0;
    w.imagePath[8] = "System32\\Drivers\\NTFS.sys";

    {
        char qualified[HC_NATIVE_LOADED_CAP + 1][HC_PATH_CAP];
        unsigned i;
        for (i = 0; i < list.count; ++i) {
            if (strchr(images[i].path, '\\')) continue;
            snprintf(qualified[i], sizeof(qualified[i]), "\\WINNT\\System32\\DRIVERS\\%s", images[i].path);
            images[i].path = qualified[i];
        }
        CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
        memcpy(images, rtmImages, sizeof(rtmImages));
    }

    w.readFail[8] = "ImagePath";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.readFail[8] = NULL;
    w.open[8] = -1;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.open[8] = 0;
    w.imagePath[8] = NULL;

    w.names[9] = "OtherNtfs";
    w.start[9] = 0;
    w.imagePath[9] = "System32\\Ntfs.sys";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.imagePath[9] = "System32\\Drivers\\Ntfs.sys";
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    w.imagePath[8] = "System32\\FsAlt.sys";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.names[9] = NULL;
    w.imagePath[9] = NULL;

    buildExporter(&noBind, NULL, 0, 1, 0, -1, -1, NULL);
    w.imagePath[8] = "System32\\Ntfs.sys";
    files[NTFS_DRIVERS].image = &noBind;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    files[NTFS_SYSTEM].image = &noBind;
    files[NTFS_DRIVERS].image = &boot;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    namesOut[0] = 0;
    files[NTFS_SYSTEM].image = &boot;

    images[RTM_BOOT_FS].path = "FsAlt.sys";
    w.imagePath[8] = "System32\\FsAlt.sys";
    addDependency(&driver, "FsAlt.sys", NULL, "Bind");
    w.names[9] = "OtherFs";
    w.start[9] = 0;
    w.imagePath[9] = "System32\\Drivers\\FsAlt.sys";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.names[9] = NULL;
    w.imagePath[9] = NULL;

    files[ALT_SYSTEM].image = &boot;
    files[ALT_DRIVERS].image = &noBind;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    files[ALT_SYSTEM].image = &noBind;
    files[ALT_DRIVERS].image = &boot;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    namesOut[0] = 0;
    w.imagePath[8] = "System32\\Drivers\\FsAlt.sys";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.imagePath[8] = NULL;

    images[RTM_BOOT_FS].path = "Extra.sys";
    w.names[9] = "Extra";
    w.start[9] = 0;
    addDependencies(&driver, imports, 4, "Bind");
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.names[9] = NULL;

    images[RTM_BOOT_FS].path = "Fastfat.sys";
    w.names[8] = "Fastfat";
    addDependency(&driver, "Fastfat.sys", NULL, "Bind");
    list.fsVolume = "FAT32";
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    list.fsVolume = "NTFS";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    images[RTM_BOOT_FS] = rtmImages[RTM_BOOT_FS];
    w.names[8] = "NTFS";
    addDependencies(&driver, imports, 4, "Bind");

    images[list.count] = images[list.count - 1];
    images[list.count - 1].path = "Extra.sys";
    images[list.count - 1].initOrder = 0;
    w.names[9] = "Extra";
    w.start[9] = 3;
    ++list.count;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    --list.count;
    w.names[9] = NULL;
    images[list.count - 1] = rtmImages[list.count - 1];

    list.fsVolume = "exFAT";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    list.fsVolume = "NTFS";
    list.fsError = 1;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    list.fsError = 0;
    ops.loaded.fileSystem = NULL;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    ops.loaded.fileSystem = loadedFileSystem;

    images[0].path = "\\WINNT\\System32\\ntkrnlpa.exe";
    files[KERNEL].name = "ntkrnlpa.exe";
    images[1].path = "\\WINNT\\System32\\halalt.dll";
    files[HAL].name = "halalt.dll";
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    files[KERNEL].name = "ntoskrnl.exe";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    files[KERNEL].name = "ntkrnlpa.exe";
    what[0] = 0;
    addDependency(&driver, "BOOTVID.DLL", "pciidex.sys", "Bind");
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    addDependency(&driver, "PCI.SYS", NULL, "Bind");
    CHECK(NEXT_START() == HC_NATIVE_LOADS);

    addDependency(&driver, "ntdll.dll", NULL, "Bind");
    CHECK(NEXT_START() == HC_NATIVE_MISSING);
    CHECK(strstr(namesOut, "ntdll.dll is not there") != NULL);
    namesOut[0] = 0;
    w.names[2] = "Unrelated";
    w.imagePath[2] = NULL;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.names[2] = "PCI";
    w.imagePath[2] = "\\SystemRoot\\System32\\Drivers\\pci.sys";
    CHECK(NEXT_START() == HC_NATIVE_MISSING);  /* Only the appended image matches ntdll.dll. */
    w.names[9] = "OtherNdis";
    w.start[9] = 0;
    w.imagePath[9] = "System32\\ndis.sys";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.imagePath[9] = "System32\\Drivers\\ndis.sys";
    addDependency(&driver, "ndis.sys", NULL, "Bind");
    CHECK(NEXT_START() == HC_NATIVE_LOADS);
    w.readFail[9] = "ImagePath";
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    w.readFail[9] = NULL;

    addDependency(&driver, "ntoskrnl.exe", NULL, "Bind");
    buildExporter(&kernel, names, 1, 1, 1, -1, 0, "USBD.Bind");
    for (start = 1; start <= 3; start += 2) {
        w.start[0] = start;
        w.group[0] = "Ndis";
        CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
        w.group[0] = NULL;
        CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
        w.group[0] = "Unlisted";
        CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    }
    buildExporter(&kernel, names, 1, 1, 1, -1, -1, NULL);
    w.start[0] = 0;
    what[0] = 0;
    CHECK(NEXT_START() == HC_NATIVE_UNREADABLE);
    CHECK(strstr(what, "boot loader binding is unreadable") != NULL);
    CHECK(w.opens == w.closes);
#undef NEXT_START
}

static void nativeScan(void)
{
    static const char *const system[] = {"NdisAllocateMemory", "NdisMRegisterMiniport", "NdisReadConfiguration"};
    static const char *const kernel[] = {"KeNothing"};
    static const char *const xp[] = {"NdisMRegisterMiniport", "NdisGetVersion"};
    static const char *const w2k[] = {"NdisMRegisterMiniport", "NdisAllocateMemory"};
    Image ndis, ntos, xpDriver, w2kDriver;
    NativeWorld w;
    char names[512], what[512];

    buildExporter(&ndis, system, 3, 1, 3, -1, -1, NULL);
    buildExporter(&ntos, kernel, 1, 1, 1, -1, -1, NULL);
    buildImporter(&xpDriver, xp, 2, NULL, 0, 1, "ntoskrnl.exe");
    buildImporter(&w2kDriver, w2k, 2, NULL, 0, 1, "ntoskrnl.exe");
#define WORLD() nativeWorld(&w, &xpDriver, &w2kDriver, &ndis, &ntos)

    /* The XP-only fixture with its device installed: named, with the name it lacks. */
    WORLD();
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_MISSING);
    CHECK(!strcmp(names, "WKWLTEST (wkwltest.sys: NdisGetVersion in NDIS.SYS)"));
    CHECK(what[0] == 0);
    /* Its device removed (the instance key gone): the system will not load it. A
     * LEGACY_ record of the service does not count. */
    WORLD();
    w.instances[2] = "USB\\ROOT_HUB\\4&1";
    w.instanceService[2] = NULL;
    w.instances[3] = NULL;
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_LOADS);
    CHECK(names[0] == 0);
    /* A device instance that is not there (unplugged) still counts. */
    WORLD();
    w.instances[2] = "USB\\VID_0525&PID_A4A2\\6&99";
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_MISSING);
    /* With no device, a service started by the system itself (Start below 3) still counts. */
    WORLD();
    w.instances[2] = NULL; w.instances[3] = NULL;
    w.start[1] = 1;
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_MISSING);
    w.closes = w.opens = 0;
    w.start[1] = 4;
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_LOADS);
    /* Released already (no adoption value, ImagePath its own): not adopted. */
    WORLD();
    w.imagePath[1] = "System32\\DRIVERS\\wkwltest.sys";
    w.image[1] = NULL;
    w.saved[1] = NULL;
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_LOADS);
    /* Kit 1.2 can restore a stale saved ImagePath after a vendor reinstall. */
    WORLD();
    w.imagePath[1] = "System32\\DRIVERS\\newvendor.sys";
    w.image[1] = NULL;
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_MISSING);
    CHECK(!strcmp(names, "WKWLTEST (wkwltest.sys: NdisGetVersion in NDIS.SYS)"));
    CHECK(!what[0]);
    w.readFail[1] = "WkNdis51Image";
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_MISSING);
    w.readFail[1] = "WkNdis51OriginalImagePath";
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_UNREADABLE);
    CHECK(!strcmp(what, "WKWLTEST: cannot read WkNdis51OriginalImagePath"));
    w.readFail[1] = NULL;
    w.files[0] = &w2kDriver;
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_LOADS);
    CHECK(!names[0] && !what[0]);
    w.files[0] = &xpDriver;
    w.start[1] = 4;
    w.instances[2] = NULL;
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_LOADS);
    CHECK(!names[0] && !what[0]);
    w.start[1] = 1;
    w.saved[1] = "C:\\elsewhere\\wkwltest.sys";
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_UNREADABLE);
    CHECK(!strcmp(what, "WKWLTEST: the saved ImagePath is not in System32\\Drivers"));
    w.imagePath[1] = "";
    w.saved[1] = "";
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_UNREADABLE);
    CHECK(!strcmp(what, "WKWLTEST: the saved ImagePath is not in System32\\Drivers"));
    w.saved[1] = "System32\\Drivers\\wkwltest.sys";
    w.fileNames[0] = NULL;
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_UNREADABLE);
    CHECK(!strcmp(what, "WKWLTEST: cannot read wkwltest.sys"));
    w.params[1] = 0;
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_LOADS);
    CHECK(!names[0] && !what[0]);
    CHECK(w.closes == w.opens);
    /* Two that cannot load are both named. */
    WORLD();
    w.files[1] = &xpDriver;
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_MISSING);
    CHECK(!strcmp(names, "WKWLTEST (wkwltest.sys: NdisGetVersion in NDIS.SYS), "
                         "E100 (e100.sys: NdisGetVersion in NDIS.SYS)"));
    /* A live stub with an inconsistent record keeps the kit. */
    WORLD();
    w.image[1] = NULL;
    w.imagePath[1] = "\\SystemRoot\\System32\\drivers\\wkn51k.sys";
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_UNREADABLE);
    CHECK(strstr(what, hcAdoptMismatch) != NULL);
    w.image[1] = "different.sys";
    CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_UNREADABLE);
    CHECK(strstr(what, hcAdoptMismatch) != NULL);
    /* An unrelated service's ImagePath longer than the buffer names no stub. */
    WORLD();
    {
        static char longPath[HC_VALUE_CAP + 8];
        memset(longPath, 'x', sizeof(longPath) - 1);
        longPath[sizeof(longPath) - 1] = 0;
        w.imagePath[0] = longPath;
        CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_MISSING);
        CHECK(what[0] == 0);
    }

    /* What cannot be read keeps the kit, never a silent pass. */
#define UNREAD(text) do { CHECK(runNative(&w, names, sizeof(names), what, sizeof(what)) == HC_NATIVE_UNREADABLE); \
    CHECK(!strcmp(what, text)); } while (0)
    WORLD(); w.nextFailAt = 1; UNREAD("cannot enumerate the services");
    WORLD(); w.open[0] = -1; UNREAD("Tcpip: cannot open the service key");
    WORLD(); w.readFail[0] = "ImagePath"; UNREAD("Tcpip: cannot read ImagePath");
    WORLD(); w.params[0] = -1; UNREAD("Tcpip: cannot open Parameters");
    WORLD(); w.readFail[1] = "WkNdis51Image"; UNREAD("WKWLTEST: cannot read WkNdis51Image");
    WORLD(); w.readFail[1] = "WkNdis51OriginalImagePath"; UNREAD("WKWLTEST: cannot read WkNdis51OriginalImagePath");
    WORLD(); w.saved[1] = NULL; UNREAD("WKWLTEST: saved adoption or current ImagePath does not match this stub");
    WORLD(); w.params[1] = 0; UNREAD("WKWLTEST: adopted with no Parameters key");
    WORLD(); w.start[1] = -1; UNREAD("WKWLTEST: cannot read Start");
    WORLD(); w.start[1] = -2; UNREAD("WKWLTEST: cannot read Start");
    WORLD(); w.enumFail = HC_ENUM_ROOT "\\USB";
    UNREAD("WKWLTEST: cannot read the keys under HKEY_LOCAL_MACHINE\\" HC_ENUM_ROOT "\\USB");
    WORLD(); w.enumFail = HC_ENUM_ROOT "\\PCI\\VEN_8086&DEV_1229";
    UNREAD("WKWLTEST: cannot read the keys under HKEY_LOCAL_MACHINE\\" HC_ENUM_ROOT "\\PCI\\VEN_8086&DEV_1229");
    WORLD(); w.serviceFail = HC_ENUM_ROOT "\\PCI\\VEN_8086&DEV_1229\\3&13c0b0c5&0&18";
    UNREAD("WKWLTEST: cannot read the Service value of HKEY_LOCAL_MACHINE\\"
           HC_ENUM_ROOT "\\PCI\\VEN_8086&DEV_1229\\3&13c0b0c5&0&18");
    WORLD(); w.saved[1] = "C:\\elsewhere\\wkwltest.sys";
    UNREAD("WKWLTEST: saved adoption or current ImagePath does not match this stub");
    WORLD(); w.fileNames[0] = NULL; UNREAD("WKWLTEST: cannot read wkwltest.sys");
    WORLD(); w.modules.unreadable = "ndis.sys";
    UNREAD("WKWLTEST: cannot read the imports of wkwltest.sys against the system's modules");
    {
        Image broken = xpDriver;
        broken.bytes[1] = 'X';
        nativeWorld(&w, &broken, &w2kDriver, &ndis, &ntos);
        UNREAD("WKWLTEST: cannot read the imports of wkwltest.sys against the system's modules");
    }
    /* Checking this non-adopted service stops at its adoption values. */
    WORLD();
    w.start[0] = -1;
    CHECK(runNativeOne(&w, "Tcpip", names, what) == HC_NATIVE_LOADS);
    CHECK(what[0] == 0);

    CHECK(hcStringLength("abc", 3) == 3);
    CHECK(hcStringLength("abc\0", 4) == 3);
    CHECK(hcStringLength("abc\0\0", 5) == 3);
    CHECK(hcStringLength("", 0) == 0);
    CHECK(hcStringLength("a\0b\0", 4) == -1);

    /* The byte count can end the list or its last entry. */
    CHECK(hcMultiHas("", 0, "A") == 0);
    CHECK(hcMultiHas("A\0", 2, "A") == 1);
    CHECK(hcMultiHas("A\0\0\0", 4, "A") == 1);
    CHECK(hcMultiHas("A", 1, "a") == 1);
    CHECK(hcMultiHas("AB", 2, "A") == 0);
    CHECK(hcMultiHas("A\0B", 3, "A") == 1);
    CHECK(hcMultiHas("A\0B", 3, "B") == 1);
    CHECK(hcMultiHas("A\0\0B", 4, "B") == 0);

    /* Device and class filter values are case insensitive and can list
     * several services. A class needs no associated device instance. */
    {
        static const char filters[] = "another-service\0WkWlTeSt\0";
        static const char unterminated[] = "WKWLTEST\0another-service";
        static const char instancePath[] = HC_ENUM_ROOT "\\USB\\VID_0525&PID_A4A2\\5&2a7c5ec7&0&1";
        static const char classPath[] = HC_CLASS_ROOT "\\" TEST_CLASS;
        char expected[sizeof(what)];
        int i;
        for (i = 0; i < 4; ++i) {
            WORLD();
            w.instanceService[2] = NULL;
            w.filterPath = i < 2 ? instancePath : classPath;
            if (i >= 2) w.instances[0] = NULL;
            w.filterName = i % 2 ? "LowerFilters" : "UpperFilters";
            w.filterData = filters;
            w.filterSize = sizeof(filters);
            CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_MISSING);
            CHECK(!strcmp(names, "WKWLTEST (wkwltest.sys: NdisGetVersion in NDIS.SYS)"));
            w.filterData = NULL;
            CHECK(HcNativeReleaseCode(runNativeOne(&w, "WKWLTEST", names, what)) == 3);
            snprintf(expected, sizeof(expected), "WKWLTEST: cannot read the filters of HKEY_LOCAL_MACHINE\\%s",
                     w.filterPath);
            CHECK(!strcmp(what, expected));
            w.filterData = unterminated;
            w.filterSize = sizeof(unterminated) - 1;
            CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_MISSING);
            CHECK(!what[0]);
            w.filterData = "";
            w.filterSize = 0;
            CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_LOADS);
            CHECK(!names[0] && !what[0]);
        }
        WORLD();
        w.instanceService[2] = NULL;
        w.filterPath = HC_ENUM_ROOT "\\Root\\LEGACY_WKWLTEST\\0000";
        w.filterName = "UpperFilters";
        w.filterData = filters;
        w.filterSize = sizeof(filters);
        CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_LOADS);
        WORLD();
        w.filterPath = HC_CLASS_ROOT "\\" TEST_CLASS;
        w.filterName = "LowerFilters";
        CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_UNREADABLE);
    }

    /* ndis51 release's check of one service. */
    WORLD();
    CHECK(HcNativeReleaseCode(runNativeOne(&w, "WKWLTEST", names, what)) == 2);
    CHECK(!strcmp(names, "WKWLTEST (wkwltest.sys: NdisGetVersion in NDIS.SYS)"));
    CHECK(HcNativeReleaseCode(runNativeOne(&w, "E100", names, what)) == 0);
    CHECK(runNativeOne(&w, "Tcpip", names, what) == HC_NATIVE_LOADS);
    CHECK(runNativeOne(&w, "NoSuchService", names, what) == HC_NATIVE_LOADS);
    w.instances[2] = NULL; w.instances[3] = NULL;
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_LOADS);
    CHECK(w.closes == w.opens);
#undef UNREAD
#undef WORLD
}

/* One adapter is enough to see whether the transaction leaves any record
 * to retry. The separate device tests exercise the individual CM calls. */
typedef struct {
    HcNdis51Journal journal;
    char owner[HC_NDIS51_SERVICE_CAP], trace[128];
    int adopted, recorded, stopped, version;
    int removing, inuse;              /* the removal marker and the in-use scan's result */
    int inuseAlways;                  /* the scan's ALWAYS argument */
    const char *fail;
    /* Non-NULL: settle, apply and adopted run the real adoption core over
     * this world, with the operations production gives on the system
     * (on XP and 2003 no copy or remove, and no identity for apply). */
    WdmAdopt *world;
} FakeNdisTransaction;

static int txnStep(FakeNdisTransaction *t, char call)
{
    size_t n = strlen(t->trace);
    CHECK(n + 1 < sizeof(t->trace));
    t->trace[n] = call;
    t->trace[n + 1] = 0;
    return strchr(t->fail, call) != NULL;
}

static int txnRead(void *c, HcNdis51Journal *journal)
{
    FakeNdisTransaction *t = c;
    *journal = t->journal;
    return txnStep(t, '?');
}

static int txnWrite(void *c, int field, const char *value)
{
    FakeNdisTransaction *t = c;
    char *values[] = { t->journal.op, t->journal.level, t->journal.phase, t->journal.copy,
                       t->journal.copyId, t->journal.service, t->journal.prior };
    const char *calls = value ? "olpkysv" : "OLPKYSV";
    char call = calls[field];
    if (field == HC_N51_PHASE && value) {
        if (!strcmp(value, "apply")) call = 'a';
        if (!strcmp(value, "enable")) call = 'e';
    }
    if (txnStep(t, call)) return 1;
    strcpy(values[field], value ? value : "");
    return 0;
}

static int txnOwner(void *c, char *owner)
{
    FakeNdisTransaction *t = c;
    strcpy(owner, t->owner);
    return txnStep(t, 'u');
}

static int txnClaim(void *c, const char *name)
{
    FakeNdisTransaction *t = c;
    if (txnStep(t, 'C')) return 1;
    strcpy(t->owner, name);
    return 0;
}

static int txnAdopted(void *c, const char *name)
{
    FakeNdisTransaction *t = c;
    CHECK(!strcmp(name, "Ether"));
    if (t->world) t->adopted = t->world->values[2].present;
    return txnStep(t, 'q') ? -1 : t->adopted;
}

/* The operations adoptionCore gives: SETTLE has identity and exists always,
 * copy and remove on 2000 only; apply has neither identity nor copy nor
 * remove on XP and 2003. */
static HcAdoption txnWorldOps(FakeNdisTransaction *t, int win2000, int settle)
{
    HcAdoption ops = ndisOps;
    ops.context = t->world;
    ops.service = "Ether";
    ops.intend = NULL;
    if (!win2000) {
        ops.copy = NULL;
        ops.remove = NULL;
        ops.taken = NULL;
        if (!settle) ops.identity = NULL;
    }
    return ops;
}

/* The table's binding is the adopted flag: 2 adopted, 1 original, and a
 * failing q an unresolved one. With a world, the real classifier. */
static int txnSettle(void *c, const char *name, const char *journalCopy, const char *journalId, int release,
                     int win2000)
{
    FakeNdisTransaction *t = c;
    CHECK(!strcmp(name, "Ether"));
    if (t->world) {
        HcAdoption ops = txnWorldOps(t, win2000, 1);
        const char *why;
        int result;
        txnStep(t, 'q');
        result = HcAdoptSettle(&ops, &HcNdis51Desc, DRIVERS, journalCopy, journalId, release, &why);
        t->world->heldIndex = 0;
        (void)why;
        return result;
    }
    (void)journalCopy;
    (void)journalId;
    (void)release;
    (void)win2000;
    return txnStep(t, 'q') ? 0 : t->adopted ? 2 : 1;
}

static int txnVersion(void *c, const char *name, const char *level)
{
    FakeNdisTransaction *t = c;
    CHECK(!strcmp(name, "Ether"));
    if (txnStep(t, 'V')) return 1;
    t->version = level[0] - '0';
    return 0;
}

static int txnApply(void *c, const char *name, int release, int win2000)
{
    FakeNdisTransaction *t = c;
    CHECK(!strcmp(name, "Ether"));
    if (win2000) CHECK(t->stopped);
    if (t->world) {
        HcAdoption ops = txnWorldOps(t, win2000, 0);
        const char *why;
        int core;
        txnStep(t, release ? 'R' : 'A');
        core = HcNdis51(&ops, DRIVERS, release, &why);
        t->world->heldIndex = 0;
        t->adopted = t->world->values[2].present;
        return HcAdoptApplyResult(core, why);
    }
    if (txnStep(t, release ? 'R' : 'A')) return 1;
    t->adopted = !release;
    return 0;
}

static int txnDevices(void *c, const char *name, int enable)
{
    FakeNdisTransaction *t = c;
    CHECK(!strcmp(name, "Ether"));
    if (enable) {
        if (txnStep(t, 'E')) return 1;
        t->recorded = t->stopped = 0;
    } else {
        /* Simulate a failure after the first adapter has been disabled. */
        CHECK(!strcmp(t->journal.service, name));
        t->recorded = t->stopped = 1;
        if (txnStep(t, 'D')) return 3; /* The device command's stop timeout. */
    }
    return 0;
}

static int txnStoppedRecord(void *c, const char *name)
{
    FakeNdisTransaction *t = c;
    CHECK(!strcmp(name, "Ether"));
    txnStep(t, 'T');
    return t->recorded && t->stopped;
}

static int txnStopped(void *c, const char *name)
{
    FakeNdisTransaction *t = c;
    CHECK(!strcmp(name, "Ether"));
    txnStep(t, 't');
    return t->stopped;
}

/* Untraced: a refusal for removal must leave an empty trace. */
static int txnRemoving(void *c)
{
    FakeNdisTransaction *t = c;
    return t->removing;
}

static int txnInUse(void *c, int always)
{
    FakeNdisTransaction *t = c;
    txnStep(t, 'i');
    t->inuseAlways = always;
    return t->inuse;
}

static void ndis51InvalidTransactionInputs(void)
{
    FakeNdisTransaction t = {0};
    HcNdis51TransactionOps ops = {
        &t, txnRead, txnWrite, txnOwner, txnClaim, txnAdopted, txnVersion,
        txnApply, txnDevices, txnStoppedRecord, txnStopped, txnSettle, txnRemoving, txnInUse, NULL, NULL
    };
    char longName[HC_NDIS51_SERVICE_CAP + 1];

    memset(longName, 'A', sizeof(longName) - 1);
    longName[sizeof(longName) - 1] = 0;
    /* A regression stops at the read instead of copying past the journal. */
    t.fail = "?";
    CHECK(HcNdis51Transact(&ops, 1, HC_N51_ADOPT, longName, "1") == 2);
    CHECK(!*t.trace);
    *t.trace = 0;
    CHECK(HcNdis51Transact(&ops, 1, HC_N51_ADOPT, "Ether", "10") == 2);
    CHECK(!*t.trace);
}

static void ndis51TransactionCases(void)
{
    /* Lowercase o/l/p/s write the journal; uppercase O/L/P/S remove it.
     * D/E cycle the devices, A/R apply the change, V/C save version and
     * ownership, and T/t check the record and stopped state. */
    static const struct {
        int command, win2000, adopted, recorded, stopped;
        const char *level, *op, *pendingLevel, *owner, *fail, *trace;
        int result, outAdopted, outRecorded, outVersion;
        const char *outOwner, *outOp, *outLevel, *outPhase;
    } cases[] = {
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","", "?uqolpsDaAVCeESOLPYK", 0,1,0,1, "Ether","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "",NULL,"","","", "?uqolpsDaACeESOLPYK", 0,1,0,-1, "Ether","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","D", "?uqolpsDeESOLPYK", 1,0,0,-1, "","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","A", "?uqolpsDaAeESOLPYK", 1,0,0,-1, "","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","V", "?uqolpsDaAVoReESOLPYK", 1,0,0,-1, "","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "0",NULL,"","","C", "?uqolpsDaAVCoReESOLPYK", 1,0,0,0, "","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","CR", "?uqolpsDaAVCoR", 4,1,1,1, "","undo","1","apply"},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","E", "?uqolpsDaAVCeE", 4,1,1,1, "Ether","adopt","1","enable"},
        {HC_N51_ADOPT, 1, 1,0,0, "0",NULL,"","","", "?uqV", 0,1,0,0, "","","",""},
        {HC_N51_ADOPT, 1, 1,0,0, "",NULL,"","","", "?uq", 0,1,0,-1, "","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","Other","", "?u", 5,0,0,-1, "Other","","",""},
        {HC_N51_RELEASE, 1, 1,0,0, "",NULL,"","Ether","", "?qolpsDaReESOLPYK", 0,0,0,-1, "Ether","","",""},
        {HC_N51_RELEASE, 1, 0,0,0, "",NULL,"","Ether","", "?q", 0,0,0,-1, "Ether","","",""},
        {HC_N51_RELEASE, 1, 1,0,0, "",NULL,"","Ether","D", "?qolpsDeESOLPYK", 1,1,0,-1, "Ether","","",""},
        {HC_N51_RELEASE, 1, 1,0,0, "",NULL,"","Ether","R", "?qolpsDaReESOLPYK", 1,1,0,-1, "Ether","","",""},
        {HC_N51_RELEASE, 1, 1,0,0, "",NULL,"","Ether","E", "?qolpsDaReE", 4,0,1,-1, "Ether","release","","enable"},
        {HC_N51_RECOVER, 1, 1,1,1, "", "adopt","1","","", "?quTVCESOLPYK", 0,1,0,1, "Ether","","",""},
        {HC_N51_RECOVER, 1, 1,1,1, "", "adopt","1","","C", "?quTVCoRESOLPYK", 0,0,0,1, "","","",""},
        {HC_N51_RECOVER, 1, 1,1,1, "", "adopt","1","","CR", "?quTVCoR", 4,1,1,1, "","undo","1","apply"},
        {HC_N51_RECOVER, 1, 1,1,1, "", "adopt","","ether","", "?quESOLPYK", 0,1,0,-1, "ether","","",""},
        {HC_N51_RECOVER, 1, 0,1,1, "", "adopt","1","","", "?qESOLPYK", 0,0,0,-1, "","","",""},
        {HC_N51_RECOVER, 1, 1,1,1, "", "release","","Ether","", "?qESOLPYK", 0,1,0,-1, "Ether","","",""},
        {HC_N51_RECOVER, 1, 1,1,1, "", "","","Ether","", "?", 4,1,1,-1, "Ether","","","apply"},
        {HC_N51_ADOPT, 1, 0,1,1, "1", "adopt","0","","E", "?qE", 4,0,1,-1, "","adopt","0","apply"},
        {HC_N51_RECOVER, 1, 1,1,0, "", "adopt","0","","", "?quTDtVCESOLPYK", 0,1,0,0, "Ether","","",""},
        {HC_N51_RECOVER, 1, 1,0,1, "", "adopt","","","D", "?quTD", 4,1,1,-1, "","adopt","","apply"},
        {HC_N51_RELEASE, 0, 1,1,1, "", "release","","Ether","", "?qESOLPYKR", 0,0,0,-1, "Ether","","",""},
        {HC_N51_RELEASE, 0, 1,1,1, "", "release","","Ether","E", "?qE", 4,1,1,-1, "Ether","release","","apply"},
        /* XP and 2003 with an adoption journal: ndis51XpRealSettle, over the real classifier. */
        {HC_N51_VERSION, 0, 1,0,0, "1",NULL,"","","", "?qV", 0,1,0,1, "","","",""},
        {HC_N51_VERSION, 0, 0,0,0, "1",NULL,"","","", "?q", 0,0,0,-1, "","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","s", "?uqolpsSOLPYK", 1,0,0,-1, "","","",""},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","a", "?uqolpsDaeE", 4,0,0,-1, "","adopt","1","enable"},
        {HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","e", "?uqolpsDaAVCeE", 4,1,0,1, "Ether","adopt","1","apply"},
        {HC_N51_RELEASE, 1, 1,0,0, "",NULL,"","Ether","O", "?qolpsDaReESOoles", 4,0,0,-1, "Ether","release","","enable"},
        {HC_N51_RECOVER, 1, 1,1,1, "", "bad","","","", "?", 4,1,1,-1, "","bad","","apply"},
        {HC_N51_RECOVER, 1, 1,1,1, "", "adopt","","","?", "?", 4,1,1,-1, "","adopt","","apply"},
        {HC_N51_RECOVER, 1, 0,0,0, "",NULL,"","","?", "?", 4,0,0,-1, "","","",""},
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        FakeNdisTransaction t = {0};
        HcNdis51TransactionOps ops = {
            &t, txnRead, txnWrite, txnOwner, txnClaim, txnAdopted, txnVersion,
            txnApply, txnDevices, txnStoppedRecord, txnStopped, txnSettle, txnRemoving, txnInUse, NULL, NULL
        };
        int result, matches;
        t.fail = cases[i].fail;
        t.adopted = cases[i].adopted;
        t.recorded = cases[i].recorded;
        t.stopped = cases[i].stopped;
        t.version = -1;
        strcpy(t.owner, cases[i].owner);
        if (cases[i].op) {
            strcpy(t.journal.service, "Ether");
            strcpy(t.journal.op, cases[i].op);
            strcpy(t.journal.level, cases[i].pendingLevel);
            strcpy(t.journal.phase, "apply");
        }
        result = HcNdis51Transact(&ops, cases[i].win2000, cases[i].command, "Ether", cases[i].level);
        matches = !strcmp(t.trace, cases[i].trace);
        if (!matches || result != cases[i].result)
            printf("transaction case %u: result %d, trace %s\n", i + 1, result, t.trace);
        CHECK(matches);
        CHECK(result == cases[i].result);
        CHECK(t.adopted == cases[i].outAdopted && t.recorded == cases[i].outRecorded);
        CHECK(t.version == cases[i].outVersion && !strcmp(t.owner, cases[i].outOwner));
        CHECK(!strcmp(t.journal.service, *cases[i].outPhase ? "Ether" : ""));
        CHECK(!*t.journal.copy && !*t.journal.copyId);
        CHECK(!strcmp(t.journal.op, cases[i].outOp));
        CHECK(!strcmp(t.journal.level, cases[i].outLevel));
        CHECK(!strcmp(t.journal.phase, cases[i].outPhase));
        /* Every disable is followed by an enable, but where an unresolved
         * binding keeps the journal and the adapter record (result 4). */
        if (strchr(t.trace, 'D') && !(result == 4 && *cases[i].outPhase && t.recorded)) {
            CHECK(strchr(t.trace, 'E') && strchr(t.trace, 'D') < strchr(t.trace, 'E'));
            CHECK(cases[i].op || (strchr(t.trace, 's') && strchr(t.trace, 's') < strchr(t.trace, 'D')));
        }
    }
}

/* The uninstall (i: the in-use scan) and the removal marker. A change
 * refused for removal reads and writes nothing; recovery and the uninstall
 * still run. An outPhase of "" means the journal is empty afterwards. */
static void ndis51UninstallCases(void)
{
    static const struct {
        const char *name;
        int command, win2000, removing, adopted, recorded, stopped;
        const char *op, *pendingLevel, *owner, *fail;
        int inuse;
        const char *trace;
        int result, outAdopted, outVersion;
        const char *outOwner, *outOp, *outPhase;
    } cases[] = {
        {"uninstall, nothing recorded, scan clear", HC_N51_UNINSTALL, 1, 0, 0,0,0,
         NULL,"","","", 0, "?ui", 0,0,-1, "","",""},
        {"uninstall on XP, nothing recorded, scan clear", HC_N51_UNINSTALL, 0, 0, 0,0,0,
         NULL,"","","", 0, "?ui", 0,0,-1, "","",""},
        {"uninstall on 2000 releases the recorded owner", HC_N51_UNINSTALL, 1, 0, 1,0,0,
         NULL,"","Ether","", 0, "?uqolpsDaReESOLPYKi", 0,0,-1, "Ether","",""},
        {"uninstall after a pending-only adoption that recovery completes", HC_N51_UNINSTALL, 1, 0, 1,1,1,
         "adopt","1","","", 0, "?quTVCESOLPYKuqolpsDaReESOLPYKi", 0,0,1, "Ether","",""},
        {"uninstall on XP releases the recorded owner", HC_N51_UNINSTALL, 0, 0, 1,0,0,
         NULL,"","Ether","", 0, "?uqRi", 0,0,-1, "Ether","",""},
        {"uninstall, release fails", HC_N51_UNINSTALL, 1, 0, 1,0,0,
         NULL,"","Ether","R", 0, "?uqolpsDaReESOLPYK", 1,1,-1, "Ether","",""},
        {"uninstall on XP, release fails", HC_N51_UNINSTALL, 0, 0, 1,0,0,
         NULL,"","Ether","R", 0, "?uqR", 1,1,-1, "Ether","",""},
        {"uninstall, release disable fails", HC_N51_UNINSTALL, 1, 0, 1,0,0,
         NULL,"","Ether","D", 0, "?uqolpsDeESOLPYK", 1,1,-1, "Ether","",""},
        {"uninstall, release enable fails", HC_N51_UNINSTALL, 1, 0, 1,0,0,
         NULL,"","Ether","E", 0, "?uqolpsDaReE", 4,0,-1, "Ether","release","enable"},
        {"uninstall, unresolved recovery", HC_N51_UNINSTALL, 1, 0, 1,1,1,
         "adopt","1","Ether","CR", 0, "?quTVCoR", 4,1,1, "Ether","undo","apply"},
        {"uninstall, unknown journal operation", HC_N51_UNINSTALL, 1, 0, 1,1,1,
         "bad","","Ether","", 0, "?", 4,1,-1, "Ether","bad","apply"},
        {"uninstall, journal unreadable", HC_N51_UNINSTALL, 1, 0, 1,0,0,
         NULL,"","Ether","?", 0, "?", 4,1,-1, "Ether","",""},
        {"uninstall, scan finds an adopted miniport", HC_N51_UNINSTALL, 1, 0, 0,0,0,
         NULL,"","","", 1, "?ui", 7,0,-1, "","",""},
        {"uninstall, scan unreadable", HC_N51_UNINSTALL, 1, 0, 0,0,0,
         NULL,"","","", 2, "?ui", 7,0,-1, "","",""},
        {"uninstall, scan after the release finds another miniport", HC_N51_UNINSTALL, 1, 0, 1,0,0,
         NULL,"","Ether","", 1, "?uqolpsDaReESOLPYKi", 7,0,-1, "Ether","",""},
        {"uninstall, owner recorded but not adopted", HC_N51_UNINSTALL, 1, 0, 0,0,0,
         NULL,"","Ether","", 0, "?uqi", 0,0,-1, "Ether","",""},
        {"uninstall, owner unreadable", HC_N51_UNINSTALL, 1, 0, 1,0,0,
         NULL,"","Ether","u", 0, "?u", 1,1,-1, "Ether","",""},
        {"uninstall, adoption state unreadable", HC_N51_UNINSTALL, 1, 0, 1,0,0,
         NULL,"","Ether","q", 0, "?uq", 1,1,-1, "Ether","",""},
        {"adoption racing with removal", HC_N51_ADOPT, 1, 1, 0,0,0,
         NULL,"","","", 0, "", 1,0,-1, "","",""},
        {"adoption racing with removal, journal pending", HC_N51_ADOPT, 1, 1, 1,1,1,
         "adopt","1","","", 0, "", 1,1,-1, "","adopt","apply"},
        {"release racing with removal", HC_N51_RELEASE, 1, 1, 1,0,0,
         NULL,"","Ether","", 0, "", 1,1,-1, "Ether","",""},
        {"release on XP racing with removal", HC_N51_RELEASE, 0, 1, 1,0,0,
         NULL,"","Ether","", 0, "", 1,1,-1, "Ether","",""},
        {"version racing with removal", HC_N51_VERSION, 0, 1, 1,0,0,
         NULL,"","Ether","", 0, "", 1,1,-1, "Ether","",""},
        {"recovery during removal", HC_N51_RECOVER, 1, 1, 1,1,1,
         "adopt","1","","", 0, "?quTVCESOLPYK", 0,1,1, "Ether","",""},
        {"uninstall during removal", HC_N51_UNINSTALL, 1, 1, 1,0,0,
         NULL,"","Ether","", 0, "?uqolpsDaReESOLPYKi", 0,0,-1, "Ether","",""},
        /* adoptionCore's settle reports a service whose key is gone as original
         * (1); the source pin in source() holds that code. */
        {"journal for a service that is not in the registry", HC_N51_RECOVER, 1, 0, 0,1,1,
         "adopt","1","","", 0, "?qESOLPYK", 0,0,-1, "","",""},
        /* transact scan, for component removal: recovery, then the scan with
         * no Ndis51 mark condition; nothing is released, the marker is no refusal. */
        {"scan, nothing recorded, clear", HC_N51_SCAN, 1, 0, 0,0,0,
         NULL,"","","", 0, "?i", 0,0,-1, "","",""},
        {"scan on XP, nothing recorded, clear", HC_N51_SCAN, 0, 0, 0,0,0,
         NULL,"","","", 0, "?i", 0,0,-1, "","",""},
        {"scan after a pending-only adoption recovered to the original, clear", HC_N51_SCAN, 1, 0, 0,1,1,
         "adopt","1","","", 0, "?qESOLPYKi", 0,0,-1, "","",""},
        {"scan after a pending-only adoption that recovery completes", HC_N51_SCAN, 1, 0, 1,1,1,
         "adopt","1","","", 1, "?quTVCESOLPYKi", 7,1,1, "Ether","",""},
        {"scan, unresolved recovery, no scan", HC_N51_SCAN, 1, 0, 1,1,1,
         "adopt","1","Ether","CR", 0, "?quTVCoR", 4,1,1, "Ether","undo","apply"},
        {"scan, journal unreadable, no scan", HC_N51_SCAN, 1, 0, 1,0,0,
         NULL,"","Ether","?", 0, "?", 4,1,-1, "Ether","",""},
        {"scan finds an adopted miniport", HC_N51_SCAN, 1, 0, 1,0,0,
         NULL,"","Ether","", 1, "?i", 7,1,-1, "Ether","",""},
        {"scan unreadable", HC_N51_SCAN, 1, 0, 0,0,0,
         NULL,"","","", 2, "?i", 7,0,-1, "","",""},
        {"scan during removal", HC_N51_SCAN, 1, 1, 0,0,0,
         NULL,"","","", 0, "?i", 0,0,-1, "","",""},
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        FakeNdisTransaction t = {0};
        HcNdis51TransactionOps ops = {
            &t, txnRead, txnWrite, txnOwner, txnClaim, txnAdopted, txnVersion,
            txnApply, txnDevices, txnStoppedRecord, txnStopped, txnSettle, txnRemoving, txnInUse, NULL, NULL
        };
        const char *name = cases[i].command == HC_N51_UNINSTALL || cases[i].command == HC_N51_SCAN ? "" : "Ether";
        const char *level = cases[i].command == HC_N51_VERSION ? "1" : "";
        int result, ok;
        t.fail = cases[i].fail;
        t.removing = cases[i].removing;
        t.adopted = cases[i].adopted;
        t.recorded = cases[i].recorded;
        t.stopped = cases[i].stopped;
        t.inuse = cases[i].inuse;
        t.version = -1;
        strcpy(t.owner, cases[i].owner);
        if (cases[i].op) {
            strcpy(t.journal.service, "Ether");
            strcpy(t.journal.op, cases[i].op);
            strcpy(t.journal.level, cases[i].pendingLevel);
            strcpy(t.journal.phase, "apply");
        }
        result = HcNdis51Transact(&ops, cases[i].win2000, cases[i].command, name, level);
        ok = !strcmp(t.trace, cases[i].trace) && result == cases[i].result &&
             t.adopted == cases[i].outAdopted && t.version == cases[i].outVersion &&
             !strcmp(t.owner, cases[i].outOwner) &&
             !strcmp(t.journal.service, *cases[i].outPhase ? "Ether" : "") &&
             !strcmp(t.journal.op, cases[i].outOp) && !strcmp(t.journal.phase, cases[i].outPhase) &&
             !*t.journal.copy && !*t.journal.copyId &&
             (!strchr(t.trace, 'i') || t.inuseAlways == (cases[i].command == HC_N51_SCAN));
        if (!ok)
            printf("uninstall case \"%s\": result %d, trace %s, adopted %d, version %d, owner \"%s\", "
                   "journal \"%s\" \"%s\" \"%s\"\n", cases[i].name, result, t.trace, t.adopted, t.version,
                   t.owner, t.journal.op, t.journal.phase, t.journal.service);
        CHECK(ok);
        /* The scan runs only last, after any release, and only then can the result be 0 or 7. */
        if (strchr(t.trace, 'i')) CHECK(t.trace[strlen(t.trace) - 1] == 'i' && (result == 0 || result == 7));
        else CHECK(result != 0 || (cases[i].command != HC_N51_UNINSTALL && cases[i].command != HC_N51_SCAN));
        /* The scan follows the read or the recovery's journal clear directly: it releases nothing. */
        if (cases[i].command == HC_N51_SCAN) {
            const char *scan = strchr(t.trace, 'i');
            CHECK(scan ? scan == t.trace + 1 || scan[-1] == 'K' : result == 4);
        }
        if (cases[i].command == HC_N51_UNINSTALL && result == 0) CHECK(!t.adopted || !*t.owner);
    }
    {
        /* The removal begins after an adoption completed: the next change is
         * refused, and the uninstall releases the recorded owner. */
        FakeNdisTransaction t = {0};
        HcNdis51TransactionOps ops = {
            &t, txnRead, txnWrite, txnOwner, txnClaim, txnAdopted, txnVersion,
            txnApply, txnDevices, txnStoppedRecord, txnStopped, txnSettle, txnRemoving, txnInUse, NULL, NULL
        };
        int adopt, refused, uninstall;
        t.fail = "";
        t.version = -1;
        adopt = HcNdis51Transact(&ops, 1, HC_N51_ADOPT, "Ether", "1");
        CHECK(adopt == 0 && t.adopted && !strcmp(t.owner, "Ether") && t.version == 1);
        t.removing = 1;
        *t.trace = 0;
        refused = HcNdis51Transact(&ops, 1, HC_N51_VERSION, "Ether", "0");
        CHECK(refused == 1 && !*t.trace && t.version == 1);
        refused = HcNdis51Transact(&ops, 1, HC_N51_ADOPT, "Ether", "0");
        CHECK(refused == 1 && !*t.trace);
        uninstall = HcNdis51Transact(&ops, 1, HC_N51_UNINSTALL, "", "");
        if (uninstall != 0 || strcmp(t.trace, "?uqolpsDaReESOLPYKi"))
            printf("case \"removal after a completed adoption\": result %d, trace %s\n", uninstall, t.trace);
        CHECK(uninstall == 0 && !strcmp(t.trace, "?uqolpsDaReESOLPYKi"));
        CHECK(!t.adopted && !t.recorded && !*t.journal.service && !*t.journal.op);
    }
}

/* XP and 2003 with an adoption journal a Windows 2000 run left before an
 * upgrade: the real HcAdoptSettle and the real core's apply over one world,
 * with the operations adoptionCore gives there (settle: identity and exists,
 * no copy or remove; apply: none of them). */
static void ndis51XpRealSettle(void)
{
    enum { XP_COMPLETE, XP_ORIGINAL, XP_NO_IMAGE, XP_SAVED_LEFT };
    static const struct {
        const char *name;
        int command, world, stopped, denied;
        const char *trace;
        int result, kept, unchanged;
    } cases[] = {
        {"XP recovery, complete private binding, stopped service", HC_N51_RECOVER, XP_COMPLETE, 1, 0,
         "?qutVCESOLPYK", 0, 0, 1},
        {"XP recovery, complete private binding, running service", HC_N51_RECOVER, XP_COMPLETE, 0, 0,
         "?qut", 4, 1, 1},
        {"XP recovery, complete private binding, service state unknown", HC_N51_RECOVER, XP_COMPLETE, -1, 0,
         "?qut", 4, 1, 1},
        /* Case "readable copy, delete denied": settle on XP reads the copy
         * read only, so an ACL that denies delete keeps it complete. */
        {"XP recovery, complete private binding, delete denied on the copy", HC_N51_RECOVER, XP_COMPLETE, 1, 1,
         "?qutVCESOLPYK", 0, 0, 1},
        {"XP recovery, original binding", HC_N51_RECOVER, XP_ORIGINAL, 1, 0,
         "?qESOLPYK", 0, 0, 1},
        {"XP recovery, partial binding without its image value", HC_N51_RECOVER, XP_NO_IMAGE, 1, 0,
         "?q", 4, 1, 1},
        {"XP recovery, original ImagePath with a saved value left", HC_N51_RECOVER, XP_SAVED_LEFT, 1, 0,
         "?q", 4, 1, 1},
        /* Recovery completes the adoption; the release of a private copy is
         * for Windows 2000 only, so the uninstall fails (1) and the kit stays. */
        {"uninstall on XP after a pending-only adoption, stopped service", HC_N51_UNINSTALL, XP_COMPLETE, 1, 0,
         "?qutVCESOLPYKuqR", 1, 0, 1},
        {"uninstall on XP after a pending-only adoption, running service", HC_N51_UNINSTALL, XP_COMPLETE, 0, 0,
         "?qut", 4, 1, 1},
        {"uninstall on XP, original binding", HC_N51_UNINSTALL, XP_ORIGINAL, 1, 0,
         "?qESOLPYKui", 0, 0, 1},
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        static WdmAdopt world;
        FakeNdisTransaction t = {0};
        HcNdis51TransactionOps ops = {
            &t, txnRead, txnWrite, txnOwner, txnClaim, txnAdopted, txnVersion,
            txnApply, txnDevices, txnStoppedRecord, txnStopped, txnSettle, txnRemoving, txnInUse, NULL, NULL
        };
        HcValue before[8];
        const char *why;
        int result, ok, fileCount;
        ndisInit(&world, "vendor.sys", 0, 1);
        ndisOps.service = "Ether";
        if (cases[i].world == XP_COMPLETE || cases[i].world == XP_NO_IMAGE)
            CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
        if (cases[i].world == XP_NO_IMAGE) world.values[2].present = 0;
        if (cases[i].world == XP_SAVED_LEFT) world.values[1] = world.values[0];
        world.deleteDenied = cases[i].denied;
        world.identityRemoves = 0;
        world.writes = world.removes = world.copies = 0;
        memcpy(before, world.values, sizeof(before));
        fileCount = world.files->count;
        t.world = &world;
        t.fail = "";
        t.recorded = 1;
        t.stopped = cases[i].stopped;
        t.version = -1;
        strcpy(t.journal.service, "Ether");
        strcpy(t.journal.op, "adopt");
        strcpy(t.journal.level, "1");
        strcpy(t.journal.phase, "apply");
        /* The adoption journaled the copy name and then its identity. */
        if (world.values[6].present) strcpy(t.journal.copy, (const char *)world.values[6].data);
        if (world.values[7].present) strcpy(t.journal.copyId, (const char *)world.values[7].data);
        result = HcNdis51Transact(&ops, 0, cases[i].command, cases[i].command == HC_N51_UNINSTALL ? "" : "Ether", "");
        ok = !strcmp(t.trace, cases[i].trace) && result == cases[i].result &&
             !strcmp(t.journal.service, cases[i].kept ? "Ether" : "") &&
             t.recorded == cases[i].kept && !world.removes && !world.copies &&
             (!cases[i].unchanged || (sameAdoptionValues(world.values, before, 8) && !world.writes)) &&
             world.files->count == fileCount && !world.identityRemoves;
        if (!result && cases[i].world == XP_COMPLETE)
            ok = ok && t.version == 1 && !strcmp(t.owner, "Ether");
        if (!ok)
            printf("XP case \"%s\": result %d, trace %s, journal \"%s\", recorded %d, writes %d, removes %d\n",
                   cases[i].name, result, t.trace, t.journal.service, t.recorded, world.writes, world.removes);
        CHECK(ok);
    }
}

/* The real transaction over the real Windows 2000 adoption core and one
 * fake world: the service values and stub copies of WdmAdopt, and the
 * journal, owner, version and adapter record of the transaction. A process
 * stop after state-changing step K freezes the world: steps 1..K take
 * effect and every later one fails without effect. An uncrashed recovery
 * must then leave no partial binding, and never enable an unresolved one. */
typedef struct {
    WdmAdopt a;                       /* first: the adoption ops read the world as a WdmAdopt */
    HcValue original;                 /* the vendor ImagePath */
    HcNdis51Journal journal;
    char owner[HC_NDIS51_SERVICE_CAP];
    int version, recorded;            /* the adapter's stopped state is a.stopped */
    int steps, crashAfter;            /* crashAfter < 0: no crash */
    int unresolved;                   /* enables of an unresolved binding */
    char unresolvedAt[128];
    const char *runName;
    char trace[512];
    /* A file another party made at the picked copy name (collide: made
     * when the name is journaled) or replaced; it must never be deleted. */
    int collide, strayAllowed;
    int byHand;                       /* the adapter was enabled by hand after the stop */
    char foreignPath[HC_PATH_CAP];
    const char *foreignId;
    /* FAILCLEAR: one more than the journal field whose next delete fails
     * with no effect. IDFLUSHFAIL: the journal write of the copy identity
     * sets the value and then fails, as a failed RegFlushKey does. */
    int failClear, idFlushFail;
    int clearChanges;                 /* the failClear delete takes effect, then its flush fails */
    int failRewrite, failNext;        /* failRewrite: the write after a failClear or failWriteValue fails too */
    int failOverrideWrite;            /* the next put-back of an override fails, with no effect */
    /* The phase on disk, beside the live one (journal.phase): a phase write
     * that reports success is durable. effectFail: phase values whose next
     * write takes effect live and then fails its flush, each once;
     * durableFail: the one of them that reached the disk all the same. */
    char durablePhase[8];
    const char *effectFail[2], *durableFail;
    /* A journal write of exactly this value fails once, with no effect, or
     * (failWriteChanges) after it took effect, as a failed flush does. */
    const char *failWriteValue;
    int failWriteChanges;
    /* The adapter overrides (writeOverride): "Ether"'s and any other
     * service's, "-" none, "0", "1". The next delete fails once
     * (failOverride), after it took effect when overrideChanges; a read
     * fails (failOverrideRead). failVersion: the next version write fails
     * once, after it took effect when versionChanges. */
    char override[2], otherOverride[2];
    int failOverride, overrideChanges, overrideDeletes, failOverrideRead, failVersion, versionChanges;
    char overrideOf[32];
    int failReport;                   /* the delete of the report override fails with no effect */
    int failReportRead;               /* a read of the report override fails */
    int versionIsReport;              /* the version write is the override WkNdis51ReportVersion */
    int failClaim;                    /* the owner write fails with no effect */
    char machine[2];                  /* the machine-wide level: "-" none, "0", "1" */
    int machineReadFail, machineWriteFail;  /* machineWriteFail: the number of the first write that fails */
    int machineWrites;
    int machineWriteChanges;          /* the failing write changes the value first */
    int machineWriteOnly;             /* the number of the one write that fails */
    char machineAtEnable[2];          /* the level when the adapters were last enabled */
    int removing;                     /* the uninstaller's removal marker */
    char settleWhy[HC_VALUE_CAP];     /* what the last settle said */
} CrashWorld;

/* What the world holds before the run: the adoption's own stub copy, a
 * copy replaced by another file, a copy whose identity cannot be read, a
 * file made at the picked name before the copy, a legacy shared-stub binding. */
enum { CRASH_OWN, CRASH_REPLACED, CRASH_UNREADABLE, CRASH_COLLISION, CRASH_LEGACY };

typedef struct {
    const char *name;
    int imports, release;
    const char *level;
    int tamper;
} CrashScenario;

/* FOREIGN: ImagePath names the copy, but another party replaced the file
 * there (the start of a release of a replaced or unreadable copy). */
enum { CRASH_ORIGINAL, CRASH_COMPLETE, CRASH_PARTIAL, CRASH_FOREIGN };
static const char *const crashClassNames[] = { "ORIGINAL", "COMPLETE", "PARTIAL", "FOREIGN" };

static void crashTrace(CrashWorld *w, char call)
{
    size_t n = strlen(w->trace);
    if (n + 1 < sizeof(w->trace)) {
        w->trace[n] = call;
        w->trace[n + 1] = 0;
    }
}

/* Numbers a state-changing step; 0 once the process has stopped. */
static int crashStep(CrashWorld *w, char call)
{
    ++w->steps;
    if (w->crashAfter >= 0 && w->steps > w->crashAfter) {
        if (w->steps == w->crashAfter + 1) crashTrace(w, '|');
        return 0;
    }
    crashTrace(w, call);
    return 1;
}

static void crashCopyWorld(CrashWorld *to, const CrashWorld *from)
{
    *to = *from;
    to->a.files = &to->a.localFiles;
}

/* The stub copies the kit made (identity STUB_ID); a file another party
 * made or replaced, or one whose identity cannot be read, is not one. */
static int crashOurFiles(const WdmFiles *files)
{
    int i, n = 0;
    for (i = 0; i < files->count; ++i)
        if (files->identities[i] && !strcmp(files->identities[i], STUB_ID)) ++n;
    return n;
}

static int crashForeignKept(const CrashWorld *w)
{
    int i;
    if (!w->foreignPath[0]) return 1;
    i = wdmFileIndex(w->a.files, w->foreignPath);
    return i >= 0 && w->a.files->identities[i] == w->foreignId;
}

/* STRAYALLOWED: a stop between the copy and the journaling of its identity
 * leaves the copy behind, as the one file of an original binding. */
static int crashClass(const CrashWorld *w)
{
    const HcValue *v = w->a.values;
    const WdmFiles *files = w->a.files;
    char image[HC_PATH_CAP], path[HC_PATH_CAP], id[96];
    const char *name;
    int i, ours = crashOurFiles(files);
    if (sameAdoptionValues(&v[0], &w->original, 1) && !v[1].present && !v[2].present &&
        !v[6].present && !v[7].present && (!ours || (w->strayAllowed && ours == 1))) return CRASH_ORIGINAL;
    /* A legacy binding: ImagePath names this scheme's shared stub, no copy. */
    if (!v[6].present && !v[7].present && !ours && hcString(&v[0]) && hcString(&v[2]) &&
        (hcSame((const char *)v[0].data, "System32\\Drivers\\WKN51.SYS") ||
         hcSame((const char *)v[0].data, "System32\\Drivers\\WKN51U.SYS") ||
         hcSame((const char *)v[0].data, "System32\\Drivers\\WKN51K.SYS")) &&
        sameAdoptionValues(&v[1], &w->original, 1) && hcSame((const char *)v[2].data, "vendor.sys"))
        return CRASH_COMPLETE;
    if (!hcString(&v[0]) || !hcString(&v[2]) || !hcString(&v[6]) || !hcString(&v[7]))
        return CRASH_PARTIAL;
    name = (const char *)v[6].data;
    if (!hcIsStubCopy(name, hcNdisCopyLead, hcNdisCopyKinds)) return CRASH_PARTIAL;
    strcpy(image, "System32\\Drivers\\");
    strcat(image, name);
    if (!hcSame(image, (const char *)v[0].data) || !sameAdoptionValues(&v[1], &w->original, 1))
        return CRASH_PARTIAL;
    if (!hcJoin(path, DRIVERS, name)) return CRASH_PARTIAL;
    i = wdmFileIndex(files, path);
    if (i >= 0 && !ours && w->foreignPath[0] && hcSame(files->paths[i], w->foreignPath)) return CRASH_FOREIGN;
    if (i < 0 || ours != 1 || !files->identities[i] ||
        strcmp(wdmFileId(files, i, id), (const char *)v[7].data)) return CRASH_PARTIAL;
    return CRASH_COMPLETE;
}

static int crashValueWrite(void *c, int which, const HcValue *v)
{
    CrashWorld *w = c;
    if (!crashStep(w, 'w')) return 0;
    if (which == HC_ADOPT_REPORT && w->failReport) return 0;
    return wdmAdoptWrite(&w->a, which, v);
}

static int crashValueRead(void *c, int which, HcValue *v)
{
    CrashWorld *w = c;
    if (which == HC_ADOPT_REPORT && w->failReportRead) return -1;
    return wdmAdoptRead(&w->a, which, v);
}

static int crashCopy(void *c, const char *from, const char *to, char *id, int cap)
{
    CrashWorld *w = c;
    if (!crashStep(w, 'c')) return 0;
    if (wdmFileIndex(w->a.files, to) >= 0) return 0;   /* exclusive creation */
    return wdmCopy(&w->a, from, to, id, cap);
}

static int crashRemove(void *c, const char *path)
{
    CrashWorld *w = c;
    if (!crashStep(w, 'x')) return 0;
    if (wdmFileIndex(w->a.files, path) < 0) return 1;
    return wdmRemove(&w->a, path);
}

static int crashJournalRead(void *c, HcNdis51Journal *journal)
{
    CrashWorld *w = c;
    crashTrace(w, '?');
    *journal = w->journal;
    return 0;
}

static int crashJournalWrite(void *c, int field, const char *value)
{
    CrashWorld *w = c;
    char *values[] = { w->journal.op, w->journal.level, w->journal.phase, w->journal.copy,
                       w->journal.copyId, w->journal.service, w->journal.prior };
    char call = (value ? "olpkysv" : "OLPKYSV")[field];
    if (field == HC_N51_PHASE && value) {
        if (!strcmp(value, "apply")) call = 'a';
        if (!strcmp(value, "enable")) call = 'e';
        if (!strcmp(value, "skip")) call = 'x';
        if (!strcmp(value, "commit")) call = 'c';
        if (!strcmp(value, "revert")) call = 'r';
    }
    if (!crashStep(w, call)) return 1;
    if (!value && w->failClear == field + 1) {
        w->failClear = 0;
        w->failNext = w->failRewrite;
        if (w->clearChanges) *values[field] = 0;
        return 1;
    }
    if (value && w->failNext) {
        w->failNext = 0;
        return 1;
    }
    if (field == HC_N51_PHASE && value) {
        unsigned i;
        for (i = 0; i < 2; ++i) {
            if (w->effectFail[i] && !strcmp(value, w->effectFail[i])) {
                w->effectFail[i] = NULL;
                strcpy(values[field], value);
                if (w->durableFail && !strcmp(value, w->durableFail)) strcpy(w->durablePhase, value);
                return 1;
            }
        }
    }
    if (value && w->failWriteValue && !strcmp(value, w->failWriteValue)) {
        w->failWriteValue = NULL;
        w->failNext = w->failRewrite;
        if (w->failWriteChanges) strcpy(values[field], value);
        return 1;
    }
    strcpy(values[field], value ? value : "");
    if (field == HC_N51_PHASE) strcpy(w->durablePhase, value ? value : "");
    return 0;
}

static int crashOwnerRead(void *c, char *owner)
{
    CrashWorld *w = c;
    crashTrace(w, 'u');
    strcpy(owner, w->owner);
    return 0;
}

static int crashClaim(void *c, const char *name)
{
    CrashWorld *w = c;
    if (!crashStep(w, 'C')) return 1;
    if (w->failClaim) return 1;
    strcpy(w->owner, name);
    return 0;
}

static int crashAdopted(void *c, const char *name)
{
    CrashWorld *w = c;
    CHECK(!strcmp(name, "Ether"));
    crashTrace(w, 'q');
    return w->a.values[2].present ? 1 : 0;
}

static int crashVersion(void *c, const char *name, const char *level)
{
    CrashWorld *w = c;
    CHECK(!strcmp(name, "Ether"));
    if (!crashStep(w, 'V')) return 1;
    if (w->failVersion) {
        w->failVersion = 0;
        if (w->versionChanges) strcpy(w->override, level);
        return 1;
    }
    strcpy(w->override, level);
    w->version = level[0] - '0';
    if (w->versionIsReport) reportValue(&w->a.values[HC_ADOPT_REPORT], 4);
    return 0;
}

/* The apply's hook: the stub copy name goes into the journal first, its
 * identity once verified. A colliding party makes a file at that name as
 * soon as it is picked. */
static int crashIntend(void *c, const char *copyName, const char *copyId)
{
    CrashWorld *w = c;
    if (copyId) return !crashJournalWrite(c, HC_N51_COPY_ID, copyId) && !w->idFlushFail;
    if (w->collide && !w->foreignPath[0]) {
        WdmFiles *files = w->a.files;
        CHECK(files->count < 4);
        snprintf(w->foreignPath, sizeof(w->foreignPath), "%s\\%s", DRIVERS, copyName);
        strcpy(files->paths[files->count], w->foreignPath);
        files->identities[files->count++] = w->foreignId = VENDOR_ID;
    }
    return !crashJournalWrite(c, HC_N51_COPY, copyName);
}

/* Maps the core's result as the transaction's apply will: 1 -> 0,
 * 0 -> 1, -1 (rollback failed) -> 4. */
static int crashApply(void *c, const char *name, int release, int win2000)
{
    CrashWorld *w = c;
    HcAdoption ops = ndisOps;
    const char *why;
    int core;
    (void)win2000;
    CHECK(!strcmp(name, "Ether"));
    ops.context = w;
    ops.write = crashValueWrite;
    ops.copy = crashCopy;
    ops.remove = crashRemove;
    ops.intend = crashIntend;
    ops.service = "Ether";
    crashTrace(w, release ? 'R' : 'A');
    core = HcNdis51(&ops, DRIVERS, release, &why);
    w->a.heldIndex = 0;                 /* adoptionCore closes the held file */
    /* As ndisTransactApply maps it: USBD.SYS missing is 3. */
    return core == 1 ? 0 : HcAdoptApplyResult(core, why);
}

/* An enable that takes effect on a partial binding, or on a complete one
 * whose adoption's version or owner write is not done, enables an
 * unresolved binding. */
static void crashEnableHook(CrashWorld *w)
{
    int cls = crashClass(w), pending = 0;
    if (cls == CRASH_COMPLETE && !strcmp(w->journal.op, "adopt"))
        pending = strcmp(w->owner, "Ether") ||
                  (*w->journal.level && w->version != w->journal.level[0] - '0');
    if (cls == CRASH_PARTIAL || pending) {
        if (!w->unresolved++)
            snprintf(w->unresolvedAt, sizeof(w->unresolvedAt), "%s, class %s%s", w->runName,
                     crashClassNames[cls], pending ? " without its version or owner" : "");
    }
}

static int crashDevices(void *c, const char *name, int enable)
{
    CrashWorld *w = c;
    CHECK(!strcmp(name, "Ether"));
    if (enable) {
        strcpy(w->machineAtEnable, w->machine);
        if (!w->recorded) {
            crashTrace(w, 'E');
            return 0;   /* nothing recorded: nothing changes */
        }
        if (!crashStep(w, 'E')) return 1;
        crashEnableHook(w);
        w->recorded = w->a.stopped = 0;
    } else {
        if (!crashStep(w, 'D')) return 1;
        w->recorded = w->a.stopped = 1;
    }
    return 0;
}

static int crashRecordedStopped(void *c, const char *name)
{
    CrashWorld *w = c;
    CHECK(!strcmp(name, "Ether"));
    crashTrace(w, 'T');
    return w->recorded && w->a.stopped;
}

static int crashStopped(void *c, const char *name)
{
    CrashWorld *w = c;
    CHECK(!strcmp(name, "Ether"));
    crashTrace(w, 't');
    return w->a.stopped;
}

/* The real HcAdoptSettle over the world, as the transaction's settle runs it. */
static int crashSettle(void *c, const char *name, const char *journalCopy, const char *journalId, int release,
                       int win2000)
{
    CrashWorld *w = c;
    HcAdoption ops = ndisOps;
    const char *why;
    int result;
    CHECK(!strcmp(name, "Ether") && win2000);
    ops.context = w;
    ops.read = crashValueRead;
    ops.write = crashValueWrite;
    ops.copy = crashCopy;
    ops.remove = crashRemove;
    ops.service = "Ether";
    crashTrace(w, 'Q');
    result = HcAdoptSettle(&ops, &HcNdis51Desc, DRIVERS, journalCopy, journalId, release, &why);
    w->a.heldIndex = 0;
    snprintf(w->settleWhy, sizeof(w->settleWhy), "%s", why);
    return result;
}

static int crashMachineRead(void *c, char *prior)
{
    CrashWorld *w = c;
    crashTrace(w, 'm');
    if (w->machineReadFail) return 1;
    strcpy(prior, w->machine);
    return 0;
}

static int crashMachineWrite(void *c, const char *value)
{
    CrashWorld *w = c;
    if (!crashStep(w, 'M')) return 1;
    ++w->machineWrites;
    if ((w->machineWriteFail && w->machineWrites >= w->machineWriteFail) ||
        w->machineWrites == w->machineWriteOnly) {
        if (w->machineWriteChanges) strcpy(w->machine, value ? value : "-");
        return 1;
    }
    strcpy(w->machine, value ? value : "-");
    return 0;
}

static int crashReadOverride(void *c, const char *service, char *prior)
{
    CrashWorld *w = c;
    crashTrace(w, 'n');
    if (w->failOverrideRead) return 1;
    strcpy(prior, strcmp(service, "Ether") ? w->otherOverride : w->override);
    return 0;
}

static int crashWriteOverride(void *c, const char *service, const char *value)
{
    CrashWorld *w = c;
    char *slot = strcmp(service, "Ether") ? w->otherOverride : w->override;
    if (!crashStep(w, value ? 'W' : 'w')) return 1;
    if (!value) {
        snprintf(w->overrideOf, sizeof(w->overrideOf), "%s", service);
        if (w->failOverride) {
            w->failOverride = 0;
            if (w->overrideChanges) strcpy(slot, "-");
            return 1;
        }
        ++w->overrideDeletes;
    } else if (w->failOverrideWrite) {
        w->failOverrideWrite = 0;
        return 1;
    }
    strcpy(slot, value ? value : "-");
    return 0;
}

static int crashRunMachine(CrashWorld *w, const char *machineValue, int command, const char *level,
                           int crashAfter, const char *runName);

static int crashRemoving(void *c)
{
    return ((CrashWorld *)c)->removing;
}

static int crashRun(CrashWorld *w, int command, const char *level, int crashAfter, const char *runName)
{
    HcNdis51TransactionOps ops = {
        NULL, crashJournalRead, crashJournalWrite, crashOwnerRead, crashClaim, crashAdopted,
        crashVersion, crashApply, crashDevices, crashRecordedStopped, crashStopped, crashSettle,
        NULL, NULL, NULL, NULL
    };
    int result;
    ops.context = w;
    w->a.heldIndex = 0;                 /* a new process holds no file */
    w->steps = 0;
    w->crashAfter = crashAfter;
    w->trace[0] = 0;
    w->runName = runName;
    result = HcNdis51Transact(&ops, 1, command, "Ether", level);
    w->crashAfter = -1;
    return result;
}

static void crashWorldInit(CrashWorld *w, int imports)
{
    memset(w, 0, sizeof(*w));
    ndisInit(&w->a, "vendor.sys", imports, 1);
    ndisOps.service = "Ether";
    w->a.stopped = 0;   /* the adapter is running */
    w->original = w->a.values[0];
    w->version = -1;
    w->crashAfter = -1;
    strcpy(w->machine, "-");
    strcpy(w->override, "-");
    strcpy(w->otherOverride, "-");
}

static int crashJournalEmpty(const CrashWorld *w)
{
    return !*w->journal.op && !*w->journal.level && !*w->journal.phase && !*w->journal.copy &&
           !*w->journal.copyId && !*w->journal.service && !*w->journal.prior;
}

static int crashSameWorld(const CrashWorld *x, const CrashWorld *y)
{
    int i;
    if (!sameAdoptionValues(x->a.values, y->a.values, 8) || x->a.files->count != y->a.files->count)
        return 0;
    for (i = 0; i < x->a.files->count; ++i)
        if (strcmp(x->a.files->paths[i], y->a.files->paths[i]) ||
            x->a.files->identities[i] != y->a.files->identities[i] ||
            x->a.files->indexes[i] != y->a.files->indexes[i] ||
            x->a.files->links[i] != y->a.files->links[i] ||
            x->a.files->tokens[i] != y->a.files->tokens[i]) return 0;
    return !strcmp(x->journal.op, y->journal.op) && !strcmp(x->journal.level, y->journal.level) &&
           !strcmp(x->journal.phase, y->journal.phase) && !strcmp(x->journal.copy, y->journal.copy) &&
           !strcmp(x->journal.copyId, y->journal.copyId) &&
           !strcmp(x->journal.service, y->journal.service) && !strcmp(x->owner, y->owner) &&
           x->version == y->version && x->recorded == y->recorded && x->a.stopped == y->a.stopped;
}

static void crashReport(const CrashScenario *s, int k, int j, const CrashWorld *w, int result,
                        const char *what)
{
    char at[32] = "";
    if (j >= 0) snprintf(at, sizeof(at), " J=%d", j);
    printf("crash case \"%s\" K=%d%s: %s; recovery result %d, class %s, owner \"%s\", version %d, "
           "recorded %d, stopped %d, journal \"%s\" \"%s\" \"%s\" \"%s\", recovery trace %s\n",
           s->name, k, at, what, result, crashClassNames[crashClass(w)], w->owner, w->version,
           w->recorded, w->a.stopped, w->journal.op, w->journal.level, w->journal.phase,
           w->journal.service, w->trace);
}

#define CRASH_EXPECT(condition, what) do { if (!(condition)) crashReport(s, k, j, w, result, what); \
    CHECK(condition); } while (0)

/* The assertions after an uncrashed recovery that returned RESULT. */
static void crashRecovered(const CrashScenario *s, int k, int j, CrashWorld *w, int result)
{
    static CrashWorld again;
    const char *before = s->release ? "Ether" : "";
    int cls = crashClass(w);
    char what[200];
    CRASH_EXPECT(result == 0 || result == 4, "recovery result is neither 0 nor 4");
    CRASH_EXPECT(crashForeignKept(w), "recovery deleted or changed a file another party made or replaced");
    if (result == 0) {
        CRASH_EXPECT(cls != CRASH_PARTIAL, "recovery returned 0 with a partial binding");
        /* The one exception: a stop between the copy and its identity's journal write. */
        CRASH_EXPECT(!crashOurFiles(w->a.files) || cls == CRASH_COMPLETE ||
                     (w->strayAllowed && crashOurFiles(w->a.files) == 1),
                     "recovery returned 0 with a stub copy file and no complete binding");
        CRASH_EXPECT(crashJournalEmpty(w), "recovery returned 0 with the journal kept");
        CRASH_EXPECT(!w->recorded && !w->a.stopped, "recovery returned 0 with the adapter not enabled");
        if (cls == CRASH_COMPLETE) {
            CRASH_EXPECT(!strcmp(w->owner, "Ether"), "complete binding without the owner");
            if (!strcmp(s->level, "1") || s->release)
                CRASH_EXPECT(w->version == 1, "complete binding without the version");
        }
        if (cls == CRASH_ORIGINAL)
            CRASH_EXPECT(!strcmp(w->owner, before), "original binding with the owner changed");
    }
    if (result == 4) {
        CRASH_EXPECT(*w->journal.service, "recovery returned 4 without the journal");
        if (cls == CRASH_PARTIAL && !w->byHand)
            CRASH_EXPECT(w->recorded && w->a.stopped,
                         "recovery returned 4 with a partial binding and the adapter enabled");
    }
    snprintf(what, sizeof(what), "enabled an unresolved binding (%d times, first during %s)",
             w->unresolved, w->unresolvedAt);
    CRASH_EXPECT(!w->unresolved, what);
    crashCopyWorld(&again, w);
    crashRun(&again, HC_N51_RECOVER, "", -1, "second recovery");
    CRASH_EXPECT(crashSameWorld(&again, w), "a second recovery changed the world");
}

/* The last step the crashed run took before its stop, and how many value writes it made. */
static char crashLastStep(const CrashWorld *w, int *writes)
{
    const char *stop = strchr(w->trace, '|'), *p;
    char last = 0;
    *writes = 0;
    for (p = w->trace; *p && (!stop || p < stop); ++p) {
        if (strchr("olpkysSOLPYKwcxDEaeCV", *p)) last = *p;
        if (*p == 'w') ++*writes;
    }
    return last;
}

/* ImagePath is the original one, and some value or stub copy of the adoption remains. */
static int crashLeftoverWindow(const CrashWorld *w)
{
    const HcValue *v = w->a.values;
    return sameAdoptionValues(&v[0], &w->original, 1) &&
           (v[1].present || v[2].present || v[6].present || v[7].present || crashOurFiles(w->a.files));
}

static void ndis51CrashInjection(void)
{
    static const CrashScenario scenarios[] = {
        { "adopt on 2000, level 1, stub copy", 0, 0, "1", CRASH_OWN },
        { "adopt on 2000, level none", 0, 0, "", CRASH_OWN },
        { "release on 2000 of a completed adoption", 0, 1, "", CRASH_OWN },
        { "release on 2000 of a completed WKN51K adoption", 2, 1, "", CRASH_OWN },
        { "release on 2000 of a replaced copy", 0, 1, "", CRASH_REPLACED },
        { "release on 2000 of a copy whose identity cannot be read", 0, 1, "", CRASH_UNREADABLE },
        { "adopt on 2000 into a destination collision", 0, 0, "1", CRASH_COLLISION },
        { "release on 2000 of a legacy shared-stub adoption", 0, 1, "", CRASH_LEGACY },
    };
    static CrashWorld start, crashed, run;
    unsigned i;
    for (i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); ++i) {
        const CrashScenario *s = &scenarios[i];
        int command = s->release ? HC_N51_RELEASE : HC_N51_ADOPT;
        int n, k, j = -1, result, expected = s->tamper == CRASH_COLLISION ? 1 : 0;
        CrashWorld *w = &run;
        crashWorldInit(&start, s->imports);
        if (s->tamper == CRASH_LEGACY) {
            /* An earlier adoption through the shared stub, with no private copy. */
            start.a.values[1] = start.original;
            value(&start.a.values[0], "System32\\Drivers\\WKN51.SYS", 2);
            value(&start.a.values[2], "vendor.sys", 1);
            strcpy(start.owner, "Ether");
            start.version = 1;
            CHECK(crashClass(&start) == CRASH_COMPLETE);
        } else if (s->release) {
            result = crashRun(&start, HC_N51_ADOPT, "1", -1, "the adoption before the release");
            CHECK(result == 0 && crashClass(&start) == CRASH_COMPLETE && start.version == 1 &&
                  !strcmp(start.owner, "Ether") && crashJournalEmpty(&start) && !start.unresolved);
        }
        if (s->tamper == CRASH_REPLACED || s->tamper == CRASH_UNREADABLE) {
            CHECK(start.a.files->count == 1);
            strcpy(start.foreignPath, start.a.files->paths[0]);
            start.foreignId = start.a.files->identities[0] = s->tamper == CRASH_REPLACED ? VENDOR_ID : NULL;
        }
        start.collide = s->tamper == CRASH_COLLISION;
        crashCopyWorld(w, &start);
        k = -1;
        result = crashRun(w, command, s->level, -1, "the uncrashed run");
        n = w->steps;
        CRASH_EXPECT(result == expected && crashJournalEmpty(w) && !w->recorded && !w->unresolved &&
                     crashForeignKept(w) &&
                     crashClass(w) == (s->release || expected ? CRASH_ORIGINAL : CRASH_COMPLETE),
                     "the uncrashed run did not complete");
        if (s->release) {
            /* A release journals the copy, then its identity, before its first
             * value write, and only a copy it deletes. */
            const char *named = strchr(w->trace, 'k'), *identified = strchr(w->trace, 'y');
            const char *written = strchr(w->trace, 'w');
            if (s->tamper == CRASH_OWN)
                CRASH_EXPECT(named && identified && written && named < identified && identified < written,
                             "the release did not journal its copy and identity before the values");
            else
                CRASH_EXPECT(!named && !identified, "the release journaled a copy it leaves");
        }
        CHECK(n > 0);
        for (k = 0; k < n; ++k) {
            int m, writes;
            char last;
            j = -1;
            crashCopyWorld(&crashed, &start);
            crashRun(&crashed, command, s->level, k, "the crashed run");
            last = crashLastStep(&crashed, &writes);
            crashed.strayAllowed = last == 'c';
            crashCopyWorld(w, &crashed);
            result = crashRun(w, HC_N51_RECOVER, "", -1, "the recovery");
            m = w->steps;
            crashRecovered(s, k, j, w, result);
            if (s->tamper == CRASH_OWN && !s->release && last == 'c')
                CRASH_EXPECT(result == 0 && crashOurFiles(w->a.files) == 1 && crashClass(w) == CRASH_ORIGINAL,
                             "a stop between the copy and its identity's journal did not leave the copy");
            if (s->tamper == CRASH_OWN && !s->release && last == 'y')
                CRASH_EXPECT(result == 0 && !w->a.files->count && crashClass(w) == CRASH_ORIGINAL,
                             "a stop after the copy's identity was journaled did not delete the copy");
            if (s->tamper == CRASH_LEGACY && last == 'D')
                CRASH_EXPECT(result == 0 && crashClass(w) == CRASH_COMPLETE,
                             "a legacy release stopped after the disable is not complete after recovery");
            if (s->tamper == CRASH_LEGACY && last == 'w' && writes == 1)
                CRASH_EXPECT(result == 0 && crashClass(w) == CRASH_ORIGINAL,
                             "a legacy release stopped after the ImagePath write is not original after recovery");
            if (i == 0 || i == 2) {
                /* The adapter runs again before the recovery (enabled by hand). */
                int leftover = crashLeftoverWindow(&crashed);
                crashCopyWorld(w, &crashed);
                w->a.stopped = 0;
                w->byHand = 1;
                result = crashRun(w, HC_N51_RECOVER, "", -1, "the recovery with the adapter running");
                crashRecovered(s, k, j, w, result);
                if (leftover)
                    CRASH_EXPECT(result == 0 && crashClass(w) == CRASH_ORIGINAL,
                                 "a leftover binding with the adapter running did not settle to original");
            }
            if (i || !m) continue;
            /* A process stop during the recovery itself, then a second recovery. */
            for (j = 0; j < m; ++j) {
                crashCopyWorld(w, &crashed);
                crashRun(w, HC_N51_RECOVER, "", j, "the crashed recovery");
                result = crashRun(w, HC_N51_RECOVER, "", -1, "the recovery after a crashed recovery");
                crashRecovered(s, k, j, w, result);
            }
        }
    }
}

#undef CRASH_EXPECT

/* A write fails and so does the rollback of an earlier write: the core
 * returns -1, and the binding is unresolved. */
static void ndis51CrashRollbackFailed(void)
{
    static CrashWorld w;
    int result;
    crashWorldInit(&w, 0);
    w.a.failAt = 5;
    w.a.failAt2 = 6;
    result = crashRun(&w, HC_N51_ADOPT, "1", -1, "rollback failed");
    if (result != 4 || !*w.journal.service || !w.recorded || !w.a.stopped || w.unresolved)
        printf("case \"rollback failed\": result %d, class %s, journal \"%s\", recorded %d, stopped %d, "
               "enabled an unresolved binding %d times, trace %s\n", result,
               crashClassNames[crashClass(&w)], w.journal.service, w.recorded, w.a.stopped,
               w.unresolved, w.trace);
    CHECK(result == 4);
    CHECK(*w.journal.service);
    CHECK(w.recorded && w.a.stopped);
    CHECK(!w.unresolved);
    CHECK(HcAdoptApplyResult(1, "") == 0 && HcAdoptApplyResult(0, "") == 1 && HcAdoptApplyResult(-1, "") == 4);
    CHECK(HcAdoptApplyResult(0, hcAdoptMissingUsbd) == 3 && HcAdoptApplyResult(-1, hcAdoptMissingUsbd) == 4);
}

/* A binding whose ImagePath names its stub copy is complete only if the
 * loader can use it: WkNdis51Image a REG_SZ driver leaf by the loader's
 * rules, equal to the leaf of the saved ImagePath, which names no loader
 * stub. Otherwise recovery keeps the journal and the adapters disabled (4). */
static void ndis51CompleteBindingChecks(void)
{
    static const struct {
        const char *name;
        const char *image;      /* NULL: as adopted */
        unsigned long imageType;
        const char *saved;      /* NULL: as adopted */
        int drive;              /* 1 image, 2 saved: given without its drive letter */
    } cases[] = {
        {"control", NULL, 0, NULL, 0},
        {"image value REG_EXPAND_SZ", "vendor.sys", 2, NULL, 0},
        {"image value REG_BINARY", "vendor.sys", 3, NULL, 0},
        {"image value with a path", "System32\\Drivers\\vendor.sys", 1, NULL, 0},
        {"image value with a slash", "x/vendor.sys", 1, NULL, 0},
        {"image value with a drive", "vendor.sys", 1, NULL, 1},
        {"image value without .sys", "vendor", 1, NULL, 0},
        {"image value empty", "", 1, NULL, 0},
        {"image value with a double dot", "vendor..sys", 1, NULL, 0},
        {"image value with a space", "ven dor.sys", 1, NULL, 0},
        {"image value that differs from the saved path's leaf", "other.sys", 1, NULL, 0},
        {"saved path names WKN51.SYS", "WKN51.SYS", 1, "System32\\Drivers\\WKN51.SYS", 0},
        {"saved path names WKN51U.SYS", "wkn51u.sys", 1, "System32\\Drivers\\WKN51U.SYS", 0},
        {"saved path names WKN51K.SYS", "WKN51K.SYS", 1, "\\SystemRoot\\System32\\Drivers\\WKN51K.SYS", 0},
        {"saved path names WKW120U.SYS", "WKW120U.SYS", 1, "System32\\Drivers\\WKW120U.SYS", 0},
        {"saved path names WKW120.SYS", "WKW120.SYS", 1, "System32\\Drivers\\WKW120.SYS", 0},
        {"saved path names a stub copy", "WNN12345.SYS", 1, "System32\\Drivers\\WNN12345.SYS", 0},
        {"saved path names a WDM 1.20 stub copy", "WKL12345.SYS", 1, "System32\\Drivers\\WKL12345.SYS", 0},
        {"saved path in an unsupported directory", NULL, 0, "System32\\Other\\vendor.sys", 0},
        {"saved path on a drive", NULL, 0, "\\Drivers\\vendor.sys", 2},
        {"saved path below the drivers folder", NULL, 0, "\\SystemRoot\\System32\\Drivers\\sub\\vendor.sys", 0},
    };
    static CrashWorld start, w, before;
    char onDrive[HC_PATH_CAP];
    unsigned i, release;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        for (release = 0; release < 2; ++release) {
            int result, ok;
            crashWorldInit(&start, 0);
            result = crashRun(&start, HC_N51_ADOPT, "1", -1, "the adoption before the check");
            CHECK(result == 0 && crashClass(&start) == CRASH_COMPLETE);
            if (cases[i].image)
                value(&start.a.values[2], cases[i].drive == 1 ? drivePath(onDrive, sizeof(onDrive), cases[i].image) :
                      cases[i].image, cases[i].imageType);
            if (cases[i].saved)
                value(&start.a.values[1], cases[i].drive == 2 ? drivePath(onDrive, sizeof(onDrive), cases[i].saved) :
                      cases[i].saved, 2);
            /* The transaction stopped after its disable and its apply phase. */
            strcpy(start.journal.service, "Ether");
            strcpy(start.journal.op, release ? "release" : "adopt");
            strcpy(start.journal.level, release ? "" : "1");
            strcpy(start.journal.phase, "apply");
            strcpy(start.journal.copy, (const char *)start.a.values[6].data);
            strcpy(start.journal.copyId, STUB_ID);
            start.recorded = start.a.stopped = 1;
            crashCopyWorld(&before, &start);
            crashCopyWorld(&w, &start);
            result = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
            if (i == 0)
                ok = result == 0 && crashJournalEmpty(&w) && !w.recorded && !w.a.stopped &&
                     crashClass(&w) == CRASH_COMPLETE;
            else
                ok = result == 4 && crashSameWorld(&w, &before) && w.recorded && w.a.stopped && !w.unresolved;
            if (!ok)
                printf("binding case \"%s\", %s journal: result %d, recorded %d, stopped %d, journal \"%s\", trace %s\n",
                       cases[i].name, release ? "release" : "adopt", result, w.recorded, w.a.stopped,
                       w.journal.service, w.trace);
            CHECK(ok);
        }
    }
}

/* The uninstall over the real adoption core: a completed adoption is
 * released back to the vendor's binding, and a second uninstall finds
 * nothing to do. */
static void ndis51UninstallReal(void)
{
    static CrashWorld w;
    int result;
    crashWorldInit(&w, 0);
    result = crashRun(&w, HC_N51_ADOPT, "1", -1, "the adoption before the uninstall");
    CHECK(result == 0 && crashClass(&w) == CRASH_COMPLETE && !strcmp(w.owner, "Ether"));
    result = crashRun(&w, HC_N51_UNINSTALL, "", -1, "the uninstall");
    if (result != 0 || crashClass(&w) != CRASH_ORIGINAL || !crashJournalEmpty(&w) || w.recorded || w.unresolved)
        printf("case \"uninstall over the adoption core\": result %d, class %s, trace %s\n", result,
               crashClassNames[crashClass(&w)], w.trace);
    CHECK(result == 0 && crashClass(&w) == CRASH_ORIGINAL && crashJournalEmpty(&w));
    CHECK(!w.recorded && !w.a.stopped && !w.unresolved);
    result = crashRun(&w, HC_N51_UNINSTALL, "", -1, "a second uninstall");
    CHECK(result == 0 && !strcmp(w.trace, "?uq") && crashClass(&w) == CRASH_ORIGINAL);
}

/* The stub copy's file identity: the adoption fingerprints the copy through
 * the handle that made it, and a release deletes a copy only when its
 * recorded identity names that very file (volume and file index) and the
 * file has one link. A replacement, a byte-identical file or a second link
 * is never bound or deleted. Adoption refuses a driver leaf that settle
 * would refuse, before any write. */
static void ndis51CopyIdentityCases(void)
{
    static const char *const refusedLeaves[] = { ".vendor.sys", "vendor..sys", "WKW120X.SYS", "wkw120.sys" };
    char longLeaf[270], id[96], other[96];
    WdmAdopt a;
    const char *why;
    int variant, rollback, moved, repl, r, ok;
    unsigned i;

    /* The identity text: the whole form names the file, a content-only
     * record an earlier HOSTCTL wrote is still read, anything else is not. */
    CHECK(hcIdentityHasIndex(STUB_ID1) && hcIdentityText(STUB_ID1));
    CHECK(hcIdentityText(STUB_ID) && !hcIdentityHasIndex(STUB_ID));
    CHECK(hcIdentityHasIndex("16777215-ffffffff-00000000-0a0b0c0d-00000001fffffffe"));
    CHECK(hcIdentityHasToken("16777215-ffffffff-00000000-0a0b0c0d-00000001fffffffe-ffffffffffffffff"));
    CHECK(strlen("16777215-ffffffff-00000000-0a0b0c0d-00000001fffffffe-ffffffffffffffff") + 1 <= HC_IDENTITY_CAP);
    CHECK(hcIdentityHasToken(STUB_ID1) && !hcIdentityHasToken(STUB_IX1) && !hcIdentityHasToken(STUB_ID));
    /* The read back of a copy just given a token: its own token, none, or another. */
    CHECK(hcIdentityTokenIs(STUB_ID1, "5eed000000000001") == 1 && hcIdentityTokenIs(STUB_IX1, "5eed000000000001") == 0 &&
          hcIdentityTokenIs(STUB_ID, "5eed000000000001") == 0 && hcIdentityTokenIs(STUB_ID1, "5eed000000000002") == -1);
    CHECK(!hcIdentityText("123456789-ffffffff-00000000-0a0b0c0d-00000001fffffffe-ffffffffffffffff"));
    CHECK(!hcIdentityText(STUB_IX1 "-5eed00000000000") && !hcIdentityText(STUB_IX1 "-5EED000000000001") &&
          !hcIdentityText(STUB_IX1 "-") && !hcIdentityText(STUB_ID1 "-0") && !hcIdentityText(STUB_ID "-5eed000000000001"));
    CHECK(hcIdentitySame(STUB_IX1, STUB_ID1) && !hcIdentitySame(STUB_ID1, STUB_IX1) &&
          !hcIdentitySame(STUB_ID1, STUB_IX1 "-5eed000000000002"));
    CHECK(hcIdentityContentSame(STUB_ID1, STUB_ID "-0000abcd-0000000000000009") &&
          hcIdentityContentSame(STUB_ID, STUB_ID1) && !hcIdentityContentSame(VENDOR_ID, STUB_ID1) &&
          !hcIdentityContentSame(STUB_ID1, VENDOR_ID "-0000abcd-0000000000000001-5eed000000000001"));
    CHECK(!hcIdentityText(STUB_ID "-0000abcd") && !hcIdentityText(STUB_ID "-0000ABCD-0000000000000001") &&
          !hcIdentityText(STUB_ID "-0000abcd-000000000000001") && !hcIdentityText(STUB_ID1 "0") &&
          !hcIdentityText(STUB_ID "-") && !hcIdentityText("123456789-0badf00d-0000cafe"));
    CHECK(hcIdentitySame(STUB_ID1, STUB_ID1) && hcIdentitySame(STUB_ID, STUB_ID1) &&
          !hcIdentitySame(STUB_ID1, STUB_ID "-0000abcd-0000000000000002") &&
          !hcIdentitySame(VENDOR_ID, STUB_ID1) && !hcIdentitySame("4096-0badf00d-0000caf", STUB_ID1));

    /* Case "scan lock failure": a lock that cannot be had other than by a
     * timeout is a failed safety check (7) for scan; the others keep theirs. */
    CHECK(HcNdis51LockExit(HC_N51_SCAN, 1) == 7 && HcNdis51LockExit(HC_N51_SCAN, 6) == 6);
    CHECK(HcNdis51LockExit(HC_N51_UNINSTALL, 1) == 1 && HcNdis51LockExit(HC_N51_UNINSTALL, 6) == 6);
    CHECK(HcNdis51LockExit(HC_N51_RECOVER, 1) == 1 && HcNdis51LockExit(HC_N51_ADOPT, 6) == 6);

    /* Case "replacement between create and reopen": another party renames
     * the new copy away and puts its own file at the name before the read back. */
    for (variant = 0; variant < 2; ++variant) for (rollback = 0; rollback < 2; ++rollback) {
        ndisInit(&a, "vendor.sys", 0, 1);
        a.swapAfterCopy = 1;
        a.swapId = variant ? STUB_ID : VENDOR_ID;
        a.failAt = rollback ? 5 : 0;
        r = HcNdis51(&ndisOps, DRIVERS, 0, &why);
        moved = wdmSlotOfIndex(a.files, a.createdIndex);
        repl = wdmSlotOfIndex(a.files, a.swapIndex);
        if (!rollback)
            ok = r == 1 && moved >= 0 && repl >= 0 && a.values[7].present &&
                 !strcmp((const char *)a.values[7].data, wdmFileId(a.files, moved, id)) &&
                 strcmp((const char *)a.values[7].data, wdmFileId(a.files, repl, other));
        else
            ok = r == 0 && moved < 0 && repl >= 0 && !strcmp(a.files->paths[repl], DRIVERS "\\WNN23EA1.SYS") &&
                 a.files->identities[repl] == a.swapId && !a.values[7].present;
        if (!ok)
            printf("case \"replacement between create and reopen\" (%s replacement%s): result %d, recorded identity "
                   "\"%s\", copy %s, replacement %s\n", variant ? "byte-identical" : "different",
                   rollback ? ", rolled back" : "", r, a.values[7].present ? (const char *)a.values[7].data : "",
                   moved >= 0 ? "kept" : "gone", repl >= 0 ? "kept" : "gone");
        CHECK(ok);
    }

    /* Case "hard-linked copy", release: a copy with a second link is left. */
    ndisInit(&a, "vendor.sys", 0, 1);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
    a.files->links[0] = 2;
    a.removes = 0;
    r = HcNdis51(&ndisOps, DRIVERS, 1, &why);
    ok = r == 1 && !a.removes && a.files->count == 1 && !a.values[6].present && strstr(why, "WNN23EA1.SYS") &&
         strstr(why, "was left");
    if (!ok) printf("case \"hard-linked copy\", release: result %d, removes %d, files %d, why \"%s\"\n",
                    r, a.removes, a.files->count, why);
    CHECK(ok);

    /* Case "legacy content-only record", release: an identity that names no
     * file proves only content, and the copy is left. */
    ndisInit(&a, "vendor.sys", 0, 1);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
    value(&a.values[7], STUB_ID, 1);
    a.removes = 0;
    r = HcNdis51(&ndisOps, DRIVERS, 1, &why);
    ok = r == 1 && !a.removes && a.files->count == 1 && strstr(why, "WNN23EA1.SYS") && strstr(why, "was left");
    if (!ok) printf("case \"legacy content-only record\", release: result %d, removes %d, files %d, why \"%s\"\n",
                    r, a.removes, a.files->count, why);
    CHECK(ok);

    /* Case "adoption of a leaf settle refuses": refused before any write. */
    memset(longLeaf, 'a', 260);
    strcpy(longLeaf + 260, ".sys");
    for (i = 0; i <= sizeof(refusedLeaves) / sizeof(refusedLeaves[0]); ++i) {
        const char *leaf = i < sizeof(refusedLeaves) / sizeof(refusedLeaves[0]) ? refusedLeaves[i] : longLeaf;
        ndisInit(&a, leaf, 0, 1);
        snprintf(a.expected, sizeof(a.expected), "%s\\%s", DRIVERS, leaf);
        r = HcNdis51(&ndisOps, DRIVERS, 0, &why);
        ok = r == 0 && !a.writes && !a.copies && !strcmp(why, "ImagePath is not a supported driver path");
        if (!ok) printf("case \"adoption of a leaf settle refuses\" (%.20s): result %d, writes %d, why \"%s\"\n",
                        leaf, r, a.writes, why);
        CHECK(ok);
    }
}

/* Stops K steps into RUN's command over START until the last step taken is
 * WANT (and, WRITES >= 0, after that many value writes); 1 with CRASHED the
 * stopped world, 0 when no stop matches. */
static int crashStopAt(CrashWorld *crashed, const CrashWorld *start, int command, const char *level,
                       char want, int writes)
{
    static CrashWorld probe;
    int k, n, made;
    crashCopyWorld(&probe, start);
    crashRun(&probe, command, level, -1, "the run to count");
    n = probe.steps;
    for (k = 0; k < n; ++k) {
        crashCopyWorld(crashed, start);
        crashRun(crashed, command, level, k, "the crashed run");
        if (crashLastStep(crashed, &made) == want && (writes < 0 || made == writes)) return 1;
    }
    return 0;
}

/* The crash world's stub copy file of the journaled or recorded name: its slot, or -1. */
static int crashCopySlot(const CrashWorld *w, const char *name)
{
    char path[HC_PATH_CAP];
    return *name && hcJoin(path, DRIVERS, name) ? wdmFileIndex(w->a.files, path) : -1;
}

static void ndis51CrashCopyIdentity(void)
{
    static const char *const names[] = { "vendor test.sys", "NETGEA~1.SYS" };
    static const CrashScenario flush = { "identity flush fails", 0, 0, "1", CRASH_OWN };
    static CrashWorld start, crashed, w;
    char name[13];
    unsigned long index;
    int variant, slot, result, ok, release, field, k, n;
    unsigned i;

    /* Case "byte-identical replacement between processes": a stop after the
     * identity journal (variant 0) or after the ImagePath write (variant 1),
     * then a different file with the same bytes at the copy's name. Case
     * "hard-linked copy" (variant 2): a second link to the copy after the
     * identity journal. Recovery never deletes either; the adapter runs again
     * only on a resolved binding. */
    for (variant = 0; variant < 3; ++variant) {
        crashWorldInit(&start, 0);
        ok = crashStopAt(&crashed, &start, HC_N51_ADOPT, "1", variant == 1 ? 'w' : 'y', variant == 1 ? 5 : 0);
        CHECK(ok);
        if (!ok) continue;
        strcpy(name, crashed.journal.copy);
        slot = crashCopySlot(&crashed, name);
        CHECK(slot >= 0);
        if (slot < 0) continue;
        if (variant < 2) crashed.a.files->indexes[slot] = ++crashed.a.files->made;
        else crashed.a.files->links[slot] = 2;
        index = crashed.a.files->indexes[slot];
        crashCopyWorld(&w, &crashed);
        w.strayAllowed = 1;
        result = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
        slot = crashCopySlot(&w, name);
        if (variant == 1)
            ok = result == 4 && slot >= 0 && w.a.files->indexes[slot] == index && *w.journal.service &&
                 w.recorded && w.a.stopped && !w.unresolved;
        else
            ok = result == 0 && slot >= 0 && w.a.files->indexes[slot] == index && crashJournalEmpty(&w) &&
                 crashClass(&w) == CRASH_ORIGINAL && !w.recorded && !w.a.stopped && !w.unresolved &&
                 strstr(w.settleWhy, name) != NULL;
        if (!ok)
            printf("case \"%s\": result %d, copy %s, journal \"%s\", recorded %d, stopped %d, settle \"%s\", trace %s\n",
                   variant == 2 ? "hard-linked copy" : variant ? "byte-identical replacement after the ImagePath write"
                   : "byte-identical replacement between processes", result, slot >= 0 ? "kept" : "deleted",
                   w.journal.service, w.recorded, w.a.stopped, w.settleWhy, w.trace);
        CHECK(ok);
    }

    /* Case "identity set, flush failed": the journal write of the copy
     * identity sets the value and reports failure. The adoption removes its
     * copy and stops (1); at any stop recovery deletes the copy, whose
     * journaled identity is its own, or leaves the binding unresolved. */
    crashWorldInit(&start, 0);
    start.idFlushFail = 1;
    crashCopyWorld(&w, &start);
    result = crashRun(&w, HC_N51_ADOPT, "1", -1, "the adoption with a failed identity flush");
    ok = result == 1 && crashJournalEmpty(&w) && !w.a.files->count && crashClass(&w) == CRASH_ORIGINAL &&
         !w.recorded && !w.a.stopped && !w.unresolved;
    if (!ok) printf("case \"identity set, flush failed\": result %d, files %d, class %s, trace %s\n",
                    result, w.a.files->count, crashClassNames[crashClass(&w)], w.trace);
    CHECK(ok);
    n = w.steps;
    for (k = 0; k < n; ++k) {
        int writes, j = -1;
        char last;
        const CrashScenario *s = &flush;
        crashCopyWorld(&crashed, &start);
        crashRun(&crashed, HC_N51_ADOPT, "1", k, "the crashed run");
        last = crashLastStep(&crashed, &writes);
        crashed.strayAllowed = last == 'c';
        crashCopyWorld(&w, &crashed);
        result = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
        crashRecovered(s, k, j, &w, result);
        if (last == 'y') {
            ok = result == 0 && !w.a.files->count && crashClass(&w) == CRASH_ORIGINAL;
            if (!ok) printf("case \"identity set, flush failed\" K=%d: result %d, files %d\n", k, result, w.a.files->count);
            CHECK(ok);
        }
    }

    /* Case "clear fails at the copy name": a journal clear that fails at
     * Ndis51PendingCopy or Ndis51PendingCopyId after an adoption or a release
     * that journaled its copy leaves nothing the next recovery refuses. */
    for (release = 0; release < 2; ++release) for (field = HC_N51_COPY; field <= HC_N51_COPY_ID; ++field) {
        int first;
        crashWorldInit(&start, 0);
        if (release) CHECK(crashRun(&start, HC_N51_ADOPT, "1", -1, "the adoption before the release") == 0);
        start.failClear = field + 1;
        crashCopyWorld(&w, &start);
        first = crashRun(&w, release ? HC_N51_RELEASE : HC_N51_ADOPT, release ? "" : "1", -1, "the run whose clear fails");
        result = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
        ok = first == 4 && result == 0 && crashJournalEmpty(&w) && !w.recorded && !w.unresolved &&
             crashClass(&w) == (release ? CRASH_ORIGINAL : CRASH_COMPLETE);
        if (!ok) printf("case \"clear fails at %s\" after %s: run %d, recovery %d, journal \"%s\" \"%s\", class %s, settle \"%s\"\n",
                        field == HC_N51_COPY ? "Ndis51PendingCopy" : "Ndis51PendingCopyId",
                        release ? "a release" : "an adoption", first, result, w.journal.service, w.journal.copyId,
                        crashClassNames[crashClass(&w)], w.settleWhy);
        CHECK(ok);
    }

    /* Case "driver leaf with a space or an 8.3 alias": a stop after the
     * adoption's final ImagePath write recovers to the complete binding. */
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        crashWorldInit(&start, 0);
        value(&start.a.values[0], names[i], 1);
        start.original = start.a.values[0];
        snprintf(start.a.expected, sizeof(start.a.expected), "%s\\%s", DRIVERS, names[i]);
        ok = crashStopAt(&crashed, &start, HC_N51_ADOPT, "1", 'w', 5);
        CHECK(ok);
        if (!ok) continue;
        crashCopyWorld(&w, &crashed);
        result = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
        ok = result == 0 && crashClass(&w) == CRASH_COMPLETE && crashJournalEmpty(&w) && !w.recorded &&
             !w.a.stopped && !strcmp(w.owner, "Ether") && w.version == 1 && !w.unresolved;
        if (!ok) printf("case \"driver leaf %s\": recovery %d, class %s, settle \"%s\", trace %s\n", names[i], result,
                        crashClassNames[crashClass(&w)], w.settleWhy, w.trace);
        CHECK(ok);
    }
}

/* The stub copy's ownership token, the stream the copy writes when it is
 * made: a file at the copy's name with the same size, hashes, volume, file
 * index and one link but no token or another token is never deleted, by a
 * release or by recovery after a stop between the identity journal and the
 * ImagePath write; the copy with its own token is. A volume with no streams
 * adopts with no token, and its copy is never deleted automatically. */
static void ndis51OwnershipTokenCases(void)
{
    static const char *const tamper[] = { "token missing", "another token", "the copy's own token" };
    static CrashWorld start, crashed, w;
    WdmAdopt a;
    const char *why;
    char name[13], id[96];
    unsigned long index;
    int variant, stop, slot, r, ok;

    CHECK(hcIdentityText(STUB_ID1) && hcIdentityHasIndex(STUB_ID1));
    CHECK(hcIdentityText(STUB_IX1) && hcIdentityHasIndex(STUB_IX1));

    /* Case "byte-identical file with the same index", release. */
    for (variant = 0; variant < 3; ++variant) {
        ndisInit(&a, "vendor.sys", 0, 1);
        r = HcNdis51(&ndisOps, DRIVERS, 0, &why);
        ok = r == 1 && a.values[7].present && !strcmp((const char *)a.values[7].data, STUB_ID1);
        if (!ok) printf("case \"ownership token\", release (%s): adoption %d, why \"%s\"\n", tamper[variant], r, why);
        CHECK(ok);
        if (variant == 0) a.files->tokens[0] = 0;
        if (variant == 1) a.files->tokens[0] = 0x99;
        a.removes = 0;
        r = HcNdis51(&ndisOps, DRIVERS, 1, &why);
        if (variant < 2)
            ok = r == 1 && !a.removes && a.files->count == 1 && a.files->indexes[0] == 1 && a.files->links[0] == 1 &&
                 !a.values[6].present && strstr(why, "WNN23EA1.SYS") && strstr(why, "was left") &&
                 strstr(why, "ownership token");
        else
            ok = r == 1 && a.removes == 1 && !a.files->count && !a.values[6].present;
        if (!ok) printf("case \"ownership token\", release (%s): result %d, removes %d, files %d, why \"%s\"\n",
                        tamper[variant], r, a.removes, a.files->count, why);
        CHECK(ok);
    }

    /* Case "byte-identical file with the same index", recovery: a stop
     * right after the identity journal (stop 0) or after the copy name's
     * value write, before the ImagePath write (stop 1). */
    for (stop = 0; stop < 2; ++stop) for (variant = 0; variant < 3; ++variant) {
        crashWorldInit(&start, 0);
        ok = crashStopAt(&crashed, &start, HC_N51_ADOPT, "1", stop ? 'w' : 'y', stop ? 4 : 0);
        CHECK(ok);
        if (!ok) continue;
        strcpy(name, crashed.journal.copy);
        slot = crashCopySlot(&crashed, name);
        CHECK(slot >= 0 && !strcmp(crashed.journal.copyId, wdmFileId(crashed.a.files, slot, id)) &&
              crashed.a.files->tokens[slot]);
        if (slot < 0) continue;
        if (variant == 0) crashed.a.files->tokens[slot] = 0;
        if (variant == 1) crashed.a.files->tokens[slot] = 0x99;
        index = crashed.a.files->indexes[slot];
        crashCopyWorld(&w, &crashed);
        w.strayAllowed = variant < 2;
        r = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
        slot = crashCopySlot(&w, name);
        ok = r == 0 && crashJournalEmpty(&w) && crashClass(&w) == CRASH_ORIGINAL && !w.recorded &&
             !w.a.stopped && !w.unresolved;
        if (variant < 2)
            ok = ok && slot >= 0 && w.a.files->indexes[slot] == index && strstr(w.settleWhy, name) != NULL;
        else
            ok = ok && slot < 0 && !w.a.files->count;
        if (!ok)
            printf("case \"ownership token\", recovery after a stop %s (%s): result %d, copy %s, journal \"%s\", "
                   "settle \"%s\", trace %s\n", stop ? "before the ImagePath write" : "after the identity journal",
                   tamper[variant], r, slot >= 0 ? "kept" : "deleted", w.journal.service, w.settleWhy, w.trace);
        CHECK(ok);
    }

    /* Case "volume without streams": the token cannot be written, the
     * adoption records the identity without one and works, and neither a
     * release nor recovery deletes the copy; the message names it. */
    ndisInit(&a, "vendor.sys", 0, 1);
    a.noStreams = 1;
    r = HcNdis51(&ndisOps, DRIVERS, 0, &why);
    ok = r == 1 && a.files->count == 1 && a.values[7].present && !strcmp((const char *)a.values[7].data, STUB_IX1);
    if (!ok) printf("case \"volume without streams\", adoption: result %d, why \"%s\"\n", r, why);
    CHECK(ok);
    a.removes = 0;
    r = HcNdis51(&ndisOps, DRIVERS, 1, &why);
    ok = r == 1 && !a.removes && a.files->count == 1 && !a.values[6].present && !a.values[7].present &&
         strstr(why, "WNN23EA1.SYS") && strstr(why, "was left") && strstr(why, "ownership token");
    if (!ok) printf("case \"volume without streams\", release: result %d, removes %d, files %d, why \"%s\"\n",
                    r, a.removes, a.files->count, why);
    CHECK(ok);
    crashWorldInit(&start, 0);
    start.a.noStreams = 1;
    ok = crashStopAt(&crashed, &start, HC_N51_ADOPT, "1", 'y', 0);
    CHECK(ok);
    if (ok) {
        strcpy(name, crashed.journal.copy);
        crashCopyWorld(&w, &crashed);
        w.strayAllowed = 1;
        r = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
        slot = crashCopySlot(&w, name);
        ok = r == 0 && slot >= 0 && crashJournalEmpty(&w) && crashClass(&w) == CRASH_ORIGINAL && !w.unresolved &&
             strstr(w.settleWhy, name) != NULL;
        if (!ok) printf("case \"volume without streams\", recovery: result %d, copy %s, settle \"%s\", trace %s\n",
                        r, slot >= 0 ? "kept" : "deleted", w.settleWhy, w.trace);
        CHECK(ok);
    }
    crashWorldInit(&start, 0);
    start.a.noStreams = 1;
    r = crashRun(&start, HC_N51_ADOPT, "1", -1, "the adoption with no streams");
    CHECK(r == 0 && crashClass(&start) == CRASH_COMPLETE);
    start.strayAllowed = 1;
    r = crashRun(&start, HC_N51_RELEASE, "", -1, "the release with no streams");
    ok = r == 0 && start.a.files->count == 1 && crashJournalEmpty(&start) && crashClass(&start) == CRASH_ORIGINAL;
    if (!ok) printf("case \"volume without streams\", transaction release: result %d, files %d, trace %s\n",
                    r, start.a.files->count, start.trace);
    CHECK(ok);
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

/* ------------------------------ native-load check inside the transactions */
static int txnNativeCode, txnNativeAllCode;

static int txnNative(void *c, const char *name)
{
    FakeNdisTransaction *t = c;
    CHECK(!strcmp(name, "Ether"));
    txnStep(t, 'N');
    return txnNativeCode;
}

static int txnNativeAll(void *c)
{
    txnStep((FakeNdisTransaction *)c, 'M');
    return txnNativeAllCode;
}

/* Case "native-load check in the transactions" (record 0044, section 3.8):
 * on Windows 2000 a release, the uninstaller's release and an adoption's
 * undo ask the native-load check before ImagePath changes; a refusal
 * leaves the adoption, journals and disables nothing for a release (8, 9),
 * keeps the journal outstanding for an undo (4), and stops the uninstall
 * before the owner is read. XP and 2003 are not asked. N: per service,
 * M: every adopted miniport. */
static void ndis51NativeTransactionCases(void)
{
    static const struct {
        const char *name;
        int command, win2000, adopted, recorded, stopped;
        const char *level, *op, *pendingLevel, *owner, *fail;
        int native, nativeAll;
        const char *trace;
        int result, outAdopted;
        const char *outPhase;
    } cases[] = {
        {"release, original lacks an import", HC_N51_RELEASE, 1, 1,0,0, "",NULL,"","Ether","", 8, 0,
         "?qN", 8, 1, ""},
        {"release, native state unreadable", HC_N51_RELEASE, 1, 1,0,0, "",NULL,"","Ether","", 9, 0,
         "?qN", 9, 1, ""},
        {"release, original binds", HC_N51_RELEASE, 1, 1,0,0, "",NULL,"","Ether","", 0, 0,
         "?qNolpsDaReESOLPYK", 0, 0, ""},
        {"release on XP is not checked", HC_N51_RELEASE, 0, 1,0,0, "",NULL,"","Ether","", 8, 8,
         "?R", 0, 0, ""},
        {"undo of an adoption whose version write failed", HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","V", 8, 0,
         "?uqolpsDaAVoN", 4, 1, "apply"},
        {"undo of an adoption whose record write failed", HC_N51_ADOPT, 1, 0,0,0, "",NULL,"","","C", 9, 0,
         "?uqolpsDaACoN", 4, 1, "apply"},
        {"undo that binds goes on", HC_N51_ADOPT, 1, 0,0,0, "1",NULL,"","","V", 0, 0,
         "?uqolpsDaAVoNReESOLPYK", 1, 0, ""},
        {"recovery's undo refused", HC_N51_RECOVER, 1, 1,1,1, "", "adopt","1","","C", 8, 0,
         "?quTVCoN", 4, 1, "apply"},
        {"recovery retries a journaled undo, refused", HC_N51_RECOVER, 1, 1,1,1, "", "undo","1","","", 8, 0,
         "?qTN", 4, 1, "apply"},
        {"recovery retries a journaled undo that binds", HC_N51_RECOVER, 1, 1,1,1, "", "undo","1","","", 0, 0,
         "?qTNRESOLPYK", 0, 0, ""},
        {"uninstall, an adopted miniport would not bind", HC_N51_UNINSTALL, 1, 1,0,0, "",NULL,"","Ether","", 0, 8,
         "?M", 8, 1, ""},
        {"uninstall, native state unreadable", HC_N51_UNINSTALL, 1, 1,0,0, "",NULL,"","Ether","", 0, 9,
         "?M", 9, 1, ""},
        {"uninstall, every miniport binds", HC_N51_UNINSTALL, 1, 1,0,0, "",NULL,"","Ether","", 0, 0,
         "?MuqNolpsDaReESOLPYKi", 0, 0, ""},
        {"uninstall on XP is not checked", HC_N51_UNINSTALL, 0, 1,0,0, "",NULL,"","Ether","", 8, 8,
         "?uqRi", 0, 0, ""},
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        FakeNdisTransaction t = {0};
        HcNdis51TransactionOps ops = {
            &t, txnRead, txnWrite, txnOwner, txnClaim, txnAdopted, txnVersion,
            txnApply, txnDevices, txnStoppedRecord, txnStopped, txnSettle, txnRemoving, txnInUse,
            txnNative, txnNativeAll
        };
        int result, ok;
        t.fail = cases[i].fail;
        t.adopted = cases[i].adopted;
        t.recorded = cases[i].recorded;
        t.stopped = cases[i].stopped;
        t.version = -1;
        strcpy(t.owner, cases[i].owner);
        if (cases[i].op) {
            strcpy(t.journal.service, "Ether");
            strcpy(t.journal.op, cases[i].op);
            strcpy(t.journal.level, cases[i].pendingLevel);
            strcpy(t.journal.phase, "apply");
        }
        txnNativeCode = cases[i].native;
        txnNativeAllCode = cases[i].nativeAll;
        result = HcNdis51Transact(&ops, cases[i].win2000, cases[i].command,
                                  cases[i].command == HC_N51_UNINSTALL ? "" : "Ether", cases[i].level);
        ok = !strcmp(t.trace, cases[i].trace) && result == cases[i].result && t.adopted == cases[i].outAdopted &&
             !strcmp(t.journal.phase, cases[i].outPhase);
        if (!ok)
            printf("case \"native-load check: %s\": result %d, trace %s, adopted %d, phase \"%s\"\n",
                   cases[i].name, result, t.trace, t.adopted, t.journal.phase);
        CHECK(ok);
    }
}

/* Case "transaction adoption without USBD.SYS": the real core under the
 * transaction gives 3, the adapters come back, the journal is cleared and
 * no copy is made. */
static void ndis51UsbdTransaction(void)
{
    FakeNdisTransaction t = {0};
    WdmAdopt world;
    HcNdis51TransactionOps ops = {
        &t, txnRead, txnWrite, txnOwner, txnClaim, txnAdopted, txnVersion,
        txnApply, txnDevices, txnStoppedRecord, txnStopped, txnSettle, txnRemoving, txnInUse, NULL, NULL
    };
    int result, ok;
    ndisInit(&world, "vendor.sys", 1, 1);
    ndisOps.service = "Ether";
    world.hasUsbd = 0;
    t.world = &world;
    t.fail = "";
    t.version = -1;
    result = HcNdis51Transact(&ops, 1, HC_N51_ADOPT, "Ether", "");
    ok = result == 3 && !strcmp(t.trace, "?uqolpsDaAeESOLPYK") && !*t.journal.service && !*t.journal.op &&
         !world.copies && !world.writes && !*t.owner;
    if (!ok)
        printf("case \"transaction adoption without USBD.SYS\": result %d, trace %s, copies %d\n", result, t.trace,
               world.copies);
    CHECK(ok);
}

/* Case "native-load check reads a private stub copy": an ImagePath naming a
 * WN copy is an adoption to the classifier, so its values must agree, and
 * the saved original that imports NdisGetVersion (an XP miniport on 2000
 * RTM) is named. */
static void nativeStubCopyCases(void)
{
    static const char *const system[] = {"NdisAllocateMemory", "NdisMRegisterMiniport", "NdisReadConfiguration"};
    static const char *const kernel[] = {"KeNothing"};
    static const char *const xp[] = {"NdisMRegisterMiniport", "NdisGetVersion"};
    static const char *const w2k[] = {"NdisMRegisterMiniport", "NdisAllocateMemory"};
    Image ndis, ntos, xpDriver, w2kDriver;
    NativeWorld w;
    char names[512], what[512];
    int ok;

    buildExporter(&ndis, system, 3, 1, 3, -1, -1, NULL);
    buildExporter(&ntos, kernel, 1, 1, 1, -1, -1, NULL);
    buildImporter(&xpDriver, xp, 2, NULL, 0, 1, "ntoskrnl.exe");
    buildImporter(&w2kDriver, w2k, 2, NULL, 0, 1, "ntoskrnl.exe");
    nativeWorld(&w, &xpDriver, &w2kDriver, &ndis, &ntos);
    w.imagePath[1] = "System32\\Drivers\\WNN1A2B3.SYS";
    CHECK(runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_MISSING);
    CHECK(!strcmp(names, "WKWLTEST (wkwltest.sys: NdisGetVersion in NDIS.SYS)"));
    /* The copy's image value disagrees with the saved path: unreadable, as
     * for a shared stub, never a guess from the saved value alone. */
    w.image[1] = "different.sys";
    ok = runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_UNREADABLE && strstr(what, hcAdoptMismatch);
    if (!ok) printf("case \"native-load check reads a private stub copy\": a WN copy is not an adoption (%s)\n", what);
    CHECK(ok);
    w.image[1] = "wkwltest.sys";
    w.readFail[1] = "WkNdis51Image";
    ok = runNativeOne(&w, "WKWLTEST", names, what) == HC_NATIVE_UNREADABLE &&
         !strcmp(what, "WKWLTEST: cannot read WkNdis51Image");
    if (!ok) printf("case \"native-load check reads a private stub copy\": the image value is not read (%s)\n", what);
    CHECK(ok);
    w.readFail[1] = NULL;
    /* A WDM 1.20 copy name is no NDIS 5.1 adoption. */
    CHECK(!hcAdoptOwnStub(&HcNdis51Desc, "System32\\Drivers\\WKL1A2B3.SYS", 1));
    CHECK(hcAdoptOwnStub(&HcNdis51Desc, "\\SystemRoot\\System32\\Drivers\\wnk1a2b3.sys", 1));
    CHECK(!hcAdoptOwnStub(&HcNdis51Desc, "System32\\Drivers\\WNK1A2B3.SYS", 0));
}

/* Case "token after a failed write": the copy is the kit's own only when
 * its token was written and flushed and then read back; matching bytes left
 * by a write whose flush failed refuse the adoption, a copy with no token
 * is kept as never deleted automatically. */
static void stubTokenOutcomeCases(void)
{
    CHECK(HcStubTokenOutcome(1, 1) == 1);
    CHECK(HcStubTokenOutcome(-1, 1) == -1);   /* bytes readable, flush failed */
    CHECK(HcStubTokenOutcome(0, 1) == -1);    /* no stream made, yet a token read */
    CHECK(HcStubTokenOutcome(1, -1) == -1);
    CHECK(HcStubTokenOutcome(-1, -1) == -1);
    CHECK(HcStubTokenOutcome(0, 0) == 0 && HcStubTokenOutcome(-1, 0) == 0 && HcStubTokenOutcome(1, 0) == 0);
}

/* Case "WDM 1.20 copy record": a new WDM 1.20 adoption records its copy by
 * the content part alone, the exact form an earlier HOSTCTL compares
 * whole (record 0039), whatever the copy operation reads back; NDIS 5.1
 * keeps the whole identity. */
static void wdm120CopyRecordCases(void)
{
    WdmAdopt a;
    const char *why;
    int ok;
    char buffer[96];
    wdmInit(&a, "vendor.sys", 0, 1);
    wdmOps.service = "example";
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    ok = a.values[7].present && a.values[7].type == 1 && !strcmp((char *)a.values[7].data, STUB_ID) &&
         a.values[7].size == sizeof(STUB_ID) && hcIdentityText((char *)a.values[7].data);
    if (!ok) printf("case \"WDM 1.20 copy record\": recorded \"%s\"\n", (char *)a.values[7].data);
    CHECK(ok);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
    CHECK(a.removes == 1 && !a.files->count && !a.values[7].present);
    ndisInit(&a, "vendor.sys", 0, 1);
    CHECK(HcNdis51(&ndisOps, DRIVERS, 0, &why) == 1);
    CHECK(!strcmp((char *)a.values[7].data, STUB_ID1));
    strcpy(buffer, STUB_ID1);
    hcIdentityContent(buffer);
    CHECK(!strcmp(buffer, STUB_ID));
    hcIdentityContent(buffer);
    CHECK(!strcmp(buffer, STUB_ID));
}

/* The same cases on hostctl.c: the token outcome decides the copy, the WDM
 * 1.20 copy has no stream, and the transactions and the standalone release
 * on Windows 2000 run the native-load check. */
static void gateSourceCases(const char *text)
{
    const char *make = strstr(text, "static int stubCopyMake(");
    const char *makeEnd = make ? strstr(make, "\n}") : NULL;
    const char *outcome = make ? strstr(make, "int mine = HcStubTokenOutcome(written, hcIdentityTokenIs(id, token));") : NULL;
    const char *plain = strstr(text, "static int stubCopyPlain(");
    const char *plainCall = plain ? strstr(plain, "return stubCopyMake(from, to, id, cap, 0);") : NULL;
    const char *choose = strstr(text, "ops.copy = !copySupported ? NULL : keys.desc->strictCopy ? stubCopyNew : stubCopyPlain;");
    const char *wire = strstr(text, "ndisTransactRemoving, ndisTransactInUse, ndisTransactNative, ndisTransactNativeAll");
    const char *native = strstr(text, "static int ndisTransactNative(void *context, const char *service)");
    const char *nativeCall = native ? strstr(native, "result = ndis51NativeRelease(service);") : NULL;
    const char *nativeAll = strstr(text, "static int ndisTransactNativeAll(void *context)");
    const char *nativeAllCall = nativeAll ? strstr(nativeAll, "result = ndis51Native(NULL);") : NULL;
    const char *standalone = strstr(text, "if (release && win2000) {");
    const char *guard = standalone ? strstr(standalone, "result = ndis51NativeRelease(argv[3]);") : NULL;
    const char *apply = standalone ? strstr(standalone, "adoptionApply(&HcNdis51Desc, argv[3], release, win2000);") : NULL;
    int ok = make && makeEnd && outcome && outcome < makeEnd && plainCall && choose;
    if (!ok)
        printf("case \"token after a failed write\": stubCopyMake does not decide by HcStubTokenOutcome, or a "
               "WDM 1.20 copy is not made without a token\n");
    CHECK(ok);
    ok = wire && nativeCall && nativeAllCall && guard && apply && guard < apply;
    if (!ok)
        printf("case \"native-load check in the transactions\": the transaction does not wire the native-load "
               "checks, or the standalone release does not run it first\n");
    CHECK(ok);
}

/* Case "stop between the release's ImagePath and override writes": a
 * Windows 2000 release restores ImagePath, then deletes the adapter's
 * report override. Recovery of a release stopped between the two deletes
 * the override (variant 0); when that delete fails it keeps the journal,
 * returns 4 and leaves the adapter disabled (variant 1). */
static void ndis51ReleaseReportCrash(void)
{
    static CrashWorld start, crashed, w;
    int variant, result, ok;
    for (variant = 0; variant < 2; ++variant) {
        crashWorldInit(&start, 0);
        result = crashRun(&start, HC_N51_ADOPT, "1", -1, "the adoption before the release");
        CHECK(result == 0 && crashClass(&start) == CRASH_COMPLETE && crashJournalEmpty(&start));
        reportValue(&start.a.values[HC_ADOPT_REPORT], 4);
        ok = crashStopAt(&crashed, &start, HC_N51_RELEASE, "", 'w', 1);
        CHECK(ok);
        if (!ok) continue;
        CHECK(crashed.a.values[HC_ADOPT_REPORT].present && !strcmp(crashed.journal.op, "release") &&
              sameAdoptionValues(&crashed.a.values[0], &crashed.original, 1));
        crashCopyWorld(&w, &crashed);
        w.failReport = variant;
        result = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
        if (!variant)
            ok = result == 0 && !w.a.values[HC_ADOPT_REPORT].present && crashJournalEmpty(&w) &&
                 crashClass(&w) == CRASH_ORIGINAL && !w.a.files->count && !w.recorded && !w.a.stopped &&
                 !w.unresolved;
        else
            ok = result == 4 && w.a.values[HC_ADOPT_REPORT].present && !strcmp(w.journal.service, "Ether") &&
                 !strcmp(w.journal.op, "release") && w.recorded && w.a.stopped && !w.unresolved;
        if (!ok)
            printf("case \"stop between the release's ImagePath and override writes\" (%s): result %d, override %d, "
                   "journal \"%s\", recorded %d, stopped %d, settle \"%s\", trace %s\n",
                   variant ? "the delete fails" : "the delete succeeds", result,
                   w.a.values[HC_ADOPT_REPORT].present, w.journal.service, w.recorded, w.a.stopped, w.settleWhy,
                   w.trace);
        CHECK(ok);
        if (variant) {
            /* A second recovery with the delete working finishes the release. */
            w.failReport = 0;
            result = crashRun(&w, HC_N51_RECOVER, "", -1, "the second recovery");
            CHECK(result == 0 && !w.a.values[HC_ADOPT_REPORT].present && crashJournalEmpty(&w) &&
                  crashClass(&w) == CRASH_ORIGINAL && !w.a.stopped);
        }
    }
    /* An interrupted adoption's settle leaves an override alone: only a
     * committed release deletes it. */
    crashWorldInit(&start, 0);
    reportValue(&start.a.values[HC_ADOPT_REPORT], 4);
    ok = crashStopAt(&crashed, &start, HC_N51_ADOPT, "1", 'D', -1);
    CHECK(ok);
    if (ok) {
        crashCopyWorld(&w, &crashed);
        result = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery of an adoption");
        CHECK(result == 0 && w.a.values[HC_ADOPT_REPORT].present && crashClass(&w) == CRASH_ORIGINAL);
    }
}

/* Case "uninstall on a newer system with a mark left": on Vista and later
 * HcNdis51Elsewhere refuses while a journal or owner is recorded, else the
 * in-use scan decides, so a manual adoption carried forward from Windows
 * 2000 with neither record keeps the stubs; the marks decide whether the
 * 2000, XP and 2003 uninstall scans. */
static void ndis51ElsewhereCases(void)
{
    static const struct {
        const char *name;
        int ndis51, ndis51k, scan;
    } marks[] = {
        { "both absent", 0, 0, 0 }, { "Ndis51 alone", 1, 0, 1 }, { "Ndis51K alone", 0, 1, 1 },
        { "Ndis51K unreadable", 0, -1, 1 }, { "Ndis51 unreadable", -1, 0, 1 }, { "both set", 1, 1, 1 },
        { "both unreadable", -1, -1, 1 },
    };
    static const struct {
        const char *name, *pending, *owner, *fail;
        int inuse, command, exit;
        const char *trace;
    } cases[] = {
        { "uninstall, nothing recorded or adopted", "", "", "", 0, HC_N51_UNINSTALL, 0, "?ui" },
        { "uninstall, a manual adoption carried forward", "", "", "", 1, HC_N51_UNINSTALL, 7, "?ui" },
        { "uninstall, the services cannot be read", "", "", "", 2, HC_N51_UNINSTALL, 7, "?ui" },
        { "uninstall, an owner recorded", "", "Ether", "", 0, HC_N51_UNINSTALL, 2, "?u" },
        { "uninstall, a journal outstanding", "Ether", "", "", 0, HC_N51_UNINSTALL, 2, "?u" },
        { "uninstall, the journal cannot be read", "", "", "?", 0, HC_N51_UNINSTALL, 2, "?u" },
        { "uninstall, the owner cannot be read", "", "", "u", 0, HC_N51_UNINSTALL, 2, "?u" },
        { "scan, a manual adoption", "", "", "", 1, HC_N51_SCAN, 7, "?ui" },
        { "scan, nothing adopted", "", "", "", 0, HC_N51_SCAN, 0, "?ui" },
    };
    FakeNdisTransaction t;
    HcNdis51TransactionOps ops = {
        NULL, txnRead, txnWrite, txnOwner, txnClaim, txnAdopted, txnVersion,
        txnApply, txnDevices, txnStoppedRecord, txnStopped, txnSettle, txnRemoving, txnInUse, NULL, NULL
    };
    unsigned i;
    int result, ok;
    ops.context = &t;
    for (i = 0; i < sizeof(marks) / sizeof(marks[0]); ++i) {
        ok = HcNdis51MarksScan(marks[i].ndis51, marks[i].ndis51k) == marks[i].scan;
        if (!ok) printf("case \"uninstall scan marks\" (%s): wrong scan decision\n", marks[i].name);
        CHECK(ok);
    }
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        memset(&t, 0, sizeof(t));
        t.fail = cases[i].fail;
        strcpy(t.journal.service, cases[i].pending);
        strcpy(t.owner, cases[i].owner);
        t.inuse = cases[i].inuse;
        t.inuseAlways = -1;
        result = HcNdis51Elsewhere(&ops, cases[i].command);
        ok = result == cases[i].exit && !strcmp(t.trace, cases[i].trace) &&
             (!strchr(cases[i].trace, 'i') || t.inuseAlways == (cases[i].command == HC_N51_SCAN)) &&
             !strcmp(t.journal.service, cases[i].pending) && !strcmp(t.owner, cases[i].owner);
        if (!ok)
            printf("case \"uninstall on a newer system with a mark left\" (%s): exit %d, trace %s\n",
                   cases[i].name, result, t.trace);
        CHECK(ok);
    }
}

/* Case "stop inside the undo of an adoption": transact adopt with a level
 * writes the override, the owner write fails and the adoption is undone by
 * a release. The journal says undo before the undo starts. A stop after the
 * undo's ImagePath write is a committed release: recovery deletes the
 * override before the adapter runs (variant 0). A stop right after the undo
 * was journaled leaves a complete binding: recovery retries the undo and
 * never completes the adoption, even when the owner write would now work
 * (variant 1). Case "complete binding with an unreadable override" (variant
 * 2): a release stopped before its ImagePath write recovers as complete
 * without reading the override. */
static void ndis51UndoCrash(void)
{
    static CrashWorld start, crashed, w;
    int variant, result, ok = 0;
    crashWorldInit(&start, 0);
    start.versionIsReport = start.failClaim = 1;
    crashCopyWorld(&w, &start);
    result = crashRun(&w, HC_N51_ADOPT, "1", -1, "the adoption undone");
    CHECK(result == 1 && crashClass(&w) == CRASH_ORIGINAL && !w.a.values[HC_ADOPT_REPORT].present &&
          crashJournalEmpty(&w) && !w.a.stopped && !*w.owner && strstr(w.trace, "VC") && strchr(w.trace, 'R'));
    for (variant = 0; variant < 3; ++variant) {
        if (variant < 2) {
            ok = crashStopAt(&crashed, &start, HC_N51_ADOPT, "1", variant ? 'o' : 'w', variant ? 5 : 6);
            if (ok)
                ok = !strcmp(crashed.journal.op, "undo") && crashed.a.values[HC_ADOPT_REPORT].present &&
                     crashed.a.stopped && (variant ? crashClass(&crashed) == CRASH_COMPLETE :
                     sameAdoptionValues(&crashed.a.values[0], &crashed.original, 1));
        } else {
            static CrashWorld adopted;
            crashWorldInit(&adopted, 0);
            CHECK(crashRun(&adopted, HC_N51_ADOPT, "1", -1, "the adoption before the release") == 0);
            reportValue(&adopted.a.values[HC_ADOPT_REPORT], 4);
            ok = crashStopAt(&crashed, &adopted, HC_N51_RELEASE, "", 'D', -1);
            if (ok) ok = crashClass(&crashed) == CRASH_COMPLETE && !strcmp(crashed.journal.op, "release");
        }
        if (!ok) {
            printf("case \"stop inside the undo of an adoption\" (variant %d): no such stop, journal op \"%s\"\n",
                   variant, crashed.journal.op);
            CHECK(ok);
            continue;
        }
        crashCopyWorld(&w, &crashed);
        w.failClaim = 0;
        w.failReportRead = variant == 2;
        result = crashRun(&w, HC_N51_RECOVER, "", -1, "the recovery");
        if (variant < 2)
            ok = result == 0 && crashClass(&w) == CRASH_ORIGINAL && !w.a.values[HC_ADOPT_REPORT].present &&
                 crashJournalEmpty(&w) && !w.a.stopped && !w.recorded && !*w.owner && !w.unresolved &&
                 !w.a.files->count;
        else
            ok = result == 0 && crashClass(&w) == CRASH_COMPLETE && crashJournalEmpty(&w) && !w.a.stopped &&
                 !w.unresolved;
        if (!ok)
            printf("case \"%s\" (variant %d): result %d, class %s, override %d, journal \"%s\" op \"%s\", "
                   "stopped %d, owner \"%s\", settle \"%s\", trace %s\n",
                   variant == 2 ? "complete binding with an unreadable override" : "stop inside the undo of an adoption",
                   variant, result, crashClassNames[crashClass(&w)], w.a.values[HC_ADOPT_REPORT].present,
                   w.journal.service, w.journal.op, w.a.stopped, w.owner, w.settleWhy, w.trace);
        CHECK(ok);
    }
}

/* Runs COMMAND with the machine-wide level MACHINEVALUE (NULL: none asked
 * for) over the crash world's own level. */
static int crashRunMachine(CrashWorld *w, const char *machineValue, int command, const char *level,
                           int crashAfter, const char *runName)
{
    HcNdis51TransactionOps ops = {
        NULL, crashJournalRead, crashJournalWrite, crashOwnerRead, crashClaim, crashAdopted,
        crashVersion, crashApply, crashDevices, crashRecordedStopped, crashStopped, crashSettle,
        NULL, NULL, NULL, NULL
    };
    HcNdis51Machine machine;
    int result;
    memset(&machine, 0, sizeof(machine));
    machine.read = crashMachineRead;
    machine.write = crashMachineWrite;
    machine.readOverride = crashReadOverride;
    machine.writeOverride = crashWriteOverride;
    ops.removing = crashRemoving;
    ops.context = machine.context = w;
    machine.value = machineValue;
    w->a.heldIndex = 0;
    w->steps = 0;
    w->crashAfter = crashAfter;
    w->trace[0] = 0;
    w->runName = runName;
    result = HcNdis51TransactMachine(&ops, &machine, 1, command, "Ether", level);
    w->crashAfter = -1;
    return result;
}

/* Case "machine-wide level under the lock": Setup gives transact adopt and
 * recover the machine-wide level, which HOSTCTL sets only once an earlier
 * journal is settled, journaling the level it found first; an adoption that
 * does not take place puts that level back, also when its recovery decides
 * so after a stop at any step, while success and exit 3 keep the new one. */
static void ndis51MachineLevel(void)
{
    static const char *const priors[] = { "-", "0", "1" }, *const values[] = { "0", "1" };
    static CrashWorld start, crashed, w;
    unsigned p;
    int run, k, n, result, ok, cls;
    for (p = 0; p < 6; ++p) {
        const char *prior = priors[p % 3], *value = values[p / 3];
        /* Success keeps the new level; the journal held the old one. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption");
        ok = result == 0 && !strcmp(w.machine, value) && !strcmp(w.machineAtEnable, value) &&
             crashClass(&w) == CRASH_COMPLETE && crashJournalEmpty(&w) &&
             !*w.journal.prior && strchr(w.trace, 'v') && strchr(w.trace, 'v') < strchr(w.trace, 'M') &&
             strchr(w.trace, 'M') < strchr(w.trace, 'D');
        if (!ok) printf("case \"machine-wide level under the lock\" (success, prior %s): result %d, level %s, trace %s\n",
                        prior, result, w.machine, w.trace);
        CHECK(ok);
        /* An undone adoption (the owner write fails) puts the old level back. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.failClaim = 1;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the undone adoption");
        ok = result == 1 && !strcmp(w.machine, prior) && !strcmp(w.machineAtEnable, prior) &&
             crashClass(&w) == CRASH_ORIGINAL && crashJournalEmpty(&w) && !w.a.stopped;
        if (!ok) printf("case \"machine-wide level under the lock\" (undone, prior %s): result %d, level %s, trace %s\n",
                        prior, result, w.machine, w.trace);
        CHECK(ok);
        /* Exit 3 (USBD.SYS missing) keeps the level asked for. */
        crashWorldInit(&w, 1);
        w.a.hasUsbd = 0;
        strcpy(w.machine, prior);
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption without USBD.SYS");
        ok = result == 3 && !strcmp(w.machine, value) && !strcmp(w.machineAtEnable, value) &&
             crashClass(&w) == CRASH_ORIGINAL && crashJournalEmpty(&w);
        if (!ok) printf("case \"machine-wide level under the lock\" (exit 3, prior %s): result %d, level %s, trace %s\n",
                        prior, result, w.machine, w.trace);
        CHECK(ok);
        /* Exit 3 whose skip cannot be recorded: 4 at once, the adapters
         * still disabled and the journal (with the level found) kept; a
         * recovery then puts the level found back, as nothing recorded the
         * skip, before it enables the adapters. */
        crashWorldInit(&w, 1);
        w.a.hasUsbd = 0;
        strcpy(w.machine, prior);
        w.failWriteValue = "skip";
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption without USBD.SYS whose skip fails");
        CHECK(result == 4 && w.journal.prior[0] == *prior && *w.journal.service && w.a.stopped && w.recorded &&
              !strchr(w.trace, 'E') && strcmp(w.journal.phase, "skip"));
        result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery of an unrecorded skip");
        CHECK(result == 0 && !strcmp(w.machine, prior) && !strcmp(w.machineAtEnable, prior) && crashJournalEmpty(&w) &&
              !w.a.stopped);
        /* An earlier journal that cannot be settled: nothing is written. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        strcpy(w.journal.service, "Ether");
        strcpy(w.journal.op, "bad");
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption after an unsettled journal");
        ok = result == 4 && !strcmp(w.machine, prior) && !strchr(w.trace, 'M');
        CHECK(ok);
        result = crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the recovery of an unsettled journal");
        CHECK(result == 4 && !strcmp(w.machine, prior));
        /* A level that cannot be read: nothing changes. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.machineReadFail = 1;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption with an unreadable level");
        CHECK(result == 1 && !strcmp(w.machine, prior) && crashJournalEmpty(&w) && !strchr(w.trace, 'D'));
        /* A level write that fails: the journal goes and nothing is disabled. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.machineWriteOnly = 1;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption whose level write fails");
        CHECK(result == 1 && !strcmp(w.machine, prior) && crashJournalEmpty(&w) && !strchr(w.trace, 'D'));
        /* The put-back write of an undone adoption fails: exit 4 with the
         * journal and its level kept; a plain recovery then puts it back. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.failClaim = 1;
        w.machineWriteFail = 2;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the undone adoption whose put-back fails");
        ok = result == 4 && !strcmp(w.machine, value) && w.journal.prior[0] == *prior && *w.journal.service &&
             w.a.stopped && w.recorded && !strchr(w.trace, 'E') && !strchr(w.trace, 'e');
        CHECK(ok);
        w.machineWriteFail = 0;
        result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery that puts it back");
        CHECK(result == 0 && !strcmp(w.machine, prior) && crashJournalEmpty(&w) && crashClass(&w) == CRASH_ORIGINAL);
        /* An adoption of a service already adopted sets the level through a
         * level journal of its own, written before the level, and deletes
         * the service's override with it. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        CHECK(crashRunMachine(&w, NULL, HC_N51_ADOPT, "", -1, "the first adoption") == 0);
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption of an adopted service");
        CHECK(result == 0 && !strcmp(w.machine, value) && crashJournalEmpty(&w) && crashClass(&w) == CRASH_COMPLETE &&
              strchr(w.trace, 'v') && strchr(w.trace, 'v') < strchr(w.trace, 'M') &&
              strchr(w.trace, 'M') < strchr(w.trace, 'w') && !strcmp(w.overrideOf, "Ether") && !strchr(w.trace, 'D'));
        /* A release journal with a level is not this format: unresolved. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        strcpy(w.journal.service, "Ether");
        strcpy(w.journal.op, "release");
        strcpy(w.journal.prior, "0");
        CHECK(crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "a release journal with a level") == 4);
        /* The level write changes the value, then fails (a failed flush):
         * the level found goes back before the journal goes (exit 1); when
         * the put-back fails as well, the journal stays (4). Nothing was
         * disabled either way. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.machineWriteChanges = 1;
        w.machineWriteOnly = 1;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption whose level flush fails");
        CHECK(result == 1 && !strcmp(w.machine, prior) && crashJournalEmpty(&w) && !strchr(w.trace, 'D'));
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.machineWriteChanges = 1;
        w.machineWriteFail = 1;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the adoption whose write and put-back fail");
        CHECK(result == 4 && w.journal.prior[0] == *prior && *w.journal.service && !strchr(w.trace, 'D'));
        /* recover with a level waits for the uninstaller; plain recovery does not. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.removing = 1;
        CHECK(crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the recovery with a level during removal") == 1 &&
              !strcmp(w.machine, prior));
        CHECK(crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the plain recovery during removal") == 0);
        /* Recover with a level sets it after a settled recovery. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        result = crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the recovery with a level");
        CHECK(result == 0 && !strcmp(w.machine, value));
        /* A stop at every step of a successful (run 0) and an undone (run 1)
         * adoption, then a plain recovery: the level is the new one exactly
         * when the adoption stands, and the old one when it does not. */
        for (run = 0; run < 3; ++run) {
            /* Run 2: USBD.SYS missing (exit 3) keeps the level asked for once
             * the skip is recorded ('x'). */
            crashWorldInit(&start, run == 2);
            if (run == 2) start.a.hasUsbd = 0;
            strcpy(start.machine, prior);
            start.failClaim = run == 1;
            crashCopyWorld(&w, &start);
            crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the run to count");
            n = w.steps;
            for (k = 0; k < n; ++k) {
                crashCopyWorld(&crashed, &start);
                crashRunMachine(&crashed, value, HC_N51_ADOPT, "", k, "the crashed run");
                crashCopyWorld(&w, &crashed);
                w.strayAllowed = 1;
                result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery");
                cls = crashClass(&w);
                {
                    const char *stop = strchr(crashed.trace, '|'), *dropped = strchr(crashed.trace, 'x');
                    int skipKept = run == 2 && dropped && (!stop || dropped < stop);
                    ok = result == 0 && crashJournalEmpty(&w) && !w.unresolved &&
                         ((cls == CRASH_ORIGINAL && !strcmp(w.machine, skipKept ? value : prior)) ||
                          (cls == CRASH_COMPLETE && !run && !strcmp(w.machine, value))) &&
                         (!strchr(w.trace, 'E') || !strcmp(w.machineAtEnable, w.machine));
                }
                if (!ok)
                    printf("case \"machine-wide level under the lock\" (%s, prior %s, level %s, stop after step %d): "
                           "result %d, class %s, level %s, trace %s\n",
                           run == 2 ? "USBD.SYS missing" : run ? "undone" : "success", prior, value, k, result,
                           crashClassNames[cls], w.machine, w.trace);
                CHECK(ok);
                /* Setup's own recovery carries the level: it ends at that level. */
                crashCopyWorld(&w, &crashed);
                w.strayAllowed = 1;
                result = crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the recovery with the level");
                CHECK(result == 0 && crashJournalEmpty(&w) && !strcmp(w.machine, value));
            }
        }
    }
}

/* Case "one recoverable level write": every path that sets the machine-wide
 * level (a new adoption, the adoption of a service already adopted, recover
 * given a level, and the put-back) journals the level found before it
 * writes, and a write that takes effect and then fails its flush puts the
 * level found back (1) or keeps the journal (4), which recovery settles. The
 * migration of the owner's override runs inside the same write. Exit 3
 * records a durable skip before any enable, also in recovery. */
static void ndis51MachineWriteCases(void)
{
    static const char *const priors[] = { "-", "0", "1" }, *const values[] = { "0", "1" };
    static CrashWorld start, crashed, w;
    unsigned p;
    int entry, k, n, result, ok;
    for (p = 0; p < 6; ++p) {
        const char *prior = priors[p % 3], *value = values[p / 3];
        /* Entries 0 recover given a level, 1 the adoption of a service
         * already adopted, 2 a new adoption. */
        for (entry = 0; entry < 3; ++entry) {
            /* recover migrates the recorded owner's override, an adoption
             * the named service's: a distinct owner tells them apart. */
            int adopt = entry > 0;
            const char *target = adopt ? "Ether" : "Owner";
            crashWorldInit(&start, 0);
            strcpy(start.owner, "Ether");
            if (entry == 1) {
                CHECK(crashRunMachine(&start, NULL, HC_N51_ADOPT, "", -1, "the first adoption") == 0);
                start.machineWrites = 0;
            }
            strcpy(start.machine, prior);
            if (entry == 0) strcpy(start.owner, "Owner");
            if (entry == 2) start.owner[0] = 0;
            /* The write takes effect, then its flush fails: the level found
             * goes back, the journal goes, nothing is disabled (1). */
            crashCopyWorld(&w, &start);
            w.machineWriteChanges = 1;
            w.machineWriteOnly = 1;
            result = crashRunMachine(&w, value, adopt ? HC_N51_ADOPT : HC_N51_RECOVER, "", -1, "the failed flush");
            /* No override was deleted before the failure; the put-back writes
             * the one found (none) again. */
            ok = result == 1 && !strcmp(w.machine, prior) && crashJournalEmpty(&w) && !strchr(w.trace, 'D') &&
                 strchr(w.trace, 'M') < strchr(w.trace, 'w') && strchr(w.trace, 'w') == strrchr(w.trace, 'w') &&
                 w.machineWrites == 2;
            if (!ok)
                printf("case \"one recoverable level write\" (entry %d, prior %s, level %s, failed flush): result %d, "
                       "level %s, trace %s\n", entry, prior, value, result, w.machine, w.trace);
            CHECK(ok);
            /* The put-back fails as well: 4 with the journal (and the level
             * found) kept; a plain recovery puts it back. */
            crashCopyWorld(&w, &start);
            w.machineWriteChanges = 1;
            w.machineWriteFail = 1;
            result = crashRunMachine(&w, value, adopt ? HC_N51_ADOPT : HC_N51_RECOVER, "", -1, "the failed put-back");
            ok = result == 4 && w.journal.prior[0] == *prior && *w.journal.service && !strchr(w.trace, 'D');
            w.machineWriteFail = w.machineWriteChanges = 0;
            ok = ok && crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery") == 0 &&
                 !strcmp(w.machine, prior) && crashJournalEmpty(&w);
            if (!ok)
                printf("case \"one recoverable level write\" (entry %d, prior %s, level %s, failed put-back): "
                       "result %d, level %s, trace %s\n", entry, prior, value, result, w.machine, w.trace);
            CHECK(ok);
            /* The migration's override delete fails, with or without effect:
             * the level found goes back (1). */
            for (k = 0; k < 2; ++k) {
                crashCopyWorld(&w, &start);
                w.failOverride = 1;
                w.overrideChanges = k;
                result = crashRunMachine(&w, value, adopt ? HC_N51_ADOPT : HC_N51_RECOVER, "", -1,
                                         "the failed override delete");
                ok = result == 1 && !strcmp(w.machine, prior) && crashJournalEmpty(&w) && !strchr(w.trace, 'D') &&
                     !strcmp(w.overrideOf, target);
                if (!ok)
                    printf("case \"one recoverable level write\" (entry %d, prior %s, level %s, override delete %d): "
                           "result %d, level %s, trace %s\n", entry, prior, value, k, result, w.machine, w.trace);
                CHECK(ok);
            }
            /* Success: journal, level, migration, in that order, before any disable. */
            crashCopyWorld(&w, &start);
            result = crashRunMachine(&w, value, adopt ? HC_N51_ADOPT : HC_N51_RECOVER, "", -1, "the level write");
            ok = result == 0 && !strcmp(w.machine, value) && crashJournalEmpty(&w) && w.overrideDeletes == 1 &&
                 w.machineWrites == 1 && !strcmp(w.overrideOf, target) && strchr(w.trace, 'v') &&
                 strchr(w.trace, 'v') < strchr(w.trace, 'M') && strchr(w.trace, 'w') &&
                 strchr(w.trace, 'M') < strchr(w.trace, 'w') && !w.a.stopped &&
                 (!strchr(w.trace, 'D') || strchr(w.trace, 'w') < strchr(w.trace, 'D'));
            if (!ok)
                printf("case \"one recoverable level write\" (entry %d, prior %s, level %s): result %d, level %s, "
                       "trace %s\n", entry, prior, value, result, w.machine, w.trace);
            CHECK(ok);
            /* A stop at every step, then a plain recovery: the level is the
             * new one exactly when the run finished its level write (a new
             * adoption: once it stands). */
            crashCopyWorld(&w, &start);
            crashRunMachine(&w, value, adopt ? HC_N51_ADOPT : HC_N51_RECOVER, "", -1, "the run to count");
            n = w.steps;
            for (k = 0; k < n; ++k) {
                const char *stop, *cleared;
                crashCopyWorld(&crashed, &start);
                crashRunMachine(&crashed, value, adopt ? HC_N51_ADOPT : HC_N51_RECOVER, "", k, "the crashed run");
                stop = strchr(crashed.trace, '|');
                /* The commit point: the phase "commit". */
                cleared = strchr(crashed.trace, 'c');
                crashCopyWorld(&w, &crashed);
                w.strayAllowed = 1;
                result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery");
                ok = result == 0 && crashJournalEmpty(&w) && !w.unresolved && !w.a.stopped &&
                     (entry == 2 ? !strcmp(w.machine, crashClass(&w) == CRASH_COMPLETE ? value : prior) :
                      !strcmp(w.machine, cleared && (!stop || cleared < stop) ? value : prior));
                if (!ok)
                    printf("case \"one recoverable level write\" (entry %d, prior %s, level %s, stop after step %d): "
                           "result %d, level %s, trace %s, recovery %s\n", entry, prior, value, k, result, w.machine,
                           crashed.trace, w.trace);
                CHECK(ok);
            }
        }
        /* The put-back of an undone adoption takes effect and fails its
         * flush: 4 before any enable, the journal kept; recovery puts the
         * level found back before it enables. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.failClaim = 1;
        w.machineWriteChanges = 1;
        w.machineWriteOnly = 2;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the put-back whose flush fails");
        ok = result == 4 && w.journal.prior[0] == *prior && *w.journal.service && w.a.stopped &&
             !strchr(w.trace, 'E');
        ok = ok && crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery") == 0 &&
             !strcmp(w.machine, prior) && !strcmp(w.machineAtEnable, prior) && crashJournalEmpty(&w);
        if (!ok) printf("case \"one recoverable level write\" (put-back, prior %s): trace %s\n", prior, w.trace);
        CHECK(ok);
        /* Exit 3 records its skip after the level write; when that record
         * takes effect and then fails its flush, nothing is enabled (4),
         * and recovery writes the skip again (flushed) before it enables
         * the adapters at the level asked for. */
        crashWorldInit(&w, 1);
        w.a.hasUsbd = 0;
        strcpy(w.machine, prior);
        w.failWriteValue = "skip";
        w.failWriteChanges = 1;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the skip whose flush fails");
        ok = result == 4 && !strcmp(w.journal.phase, "skip") && w.a.stopped && !strchr(w.trace, 'E');
        ok = ok && crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery of the skip") == 0 &&
             strchr(w.trace, 'x') && strchr(w.trace, 'E') && strchr(w.trace, 'x') < strchr(w.trace, 'E') &&
             !strcmp(w.machine, value) && !strcmp(w.machineAtEnable, value) && crashJournalEmpty(&w);
        if (!ok) printf("case \"one recoverable level write\" (skip flush, prior %s): trace %s\n", prior, w.trace);
        CHECK(ok);
        /* The same, and recovery cannot write the skip again: 4, nothing enabled. */
        crashWorldInit(&w, 1);
        w.a.hasUsbd = 0;
        strcpy(w.machine, prior);
        w.failWriteValue = "skip";
        w.failWriteChanges = 1;
        CHECK(crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the skip whose flush fails") == 4);
        w.failWriteValue = "skip";
        result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery whose skip fails");
        CHECK(result == 4 && w.a.stopped && !strchr(w.trace, 'E') && *w.journal.service);
        /* The final clear of an exit 3 deletes the level found last; that
         * delete takes effect and fails its flush (4, after the enable):
         * Pending went first, so recovery changes nothing. */
        crashWorldInit(&w, 1);
        w.a.hasUsbd = 0;
        strcpy(w.machine, prior);
        w.failClear = HC_N51_PRIOR + 1;
        w.clearChanges = 1;
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "", -1, "the exit 3 whose prior delete fails its flush");
        ok = result == 4 && !*w.journal.service && !strcmp(w.machineAtEnable, value);
        ok = ok && crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery") == 0 &&
             !strcmp(w.machine, value) && crashJournalEmpty(&w);
        if (!ok) printf("case \"one recoverable level write\" (prior delete, prior %s): trace %s\n", prior, w.trace);
        CHECK(ok);
        /* A skip with no level found, or on a binding that is not original,
         * is not this format: unresolved, nothing enabled. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        strcpy(w.journal.service, "Ether");
        strcpy(w.journal.op, "adopt");
        strcpy(w.journal.phase, "skip");
        CHECK(crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "a skip without a level") == 4 &&
              !strcmp(w.machine, prior));
        crashWorldInit(&w, 0);
        CHECK(crashRunMachine(&w, NULL, HC_N51_ADOPT, "", -1, "the adoption") == 0);
        strcpy(w.machine, prior);
        strcpy(w.journal.service, "Ether");
        strcpy(w.journal.op, "adopt");
        strcpy(w.journal.phase, "skip");
        strcpy(w.journal.prior, "0-");
        CHECK(crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "a skip on a complete binding") == 4 &&
              !strcmp(w.machine, prior));
        /* A level journal with no level found is unresolved. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        strcpy(w.journal.service, hcNdis51LevelService);
        strcpy(w.journal.op, "level");
        CHECK(crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "a level journal without a level") == 4 &&
              !strcmp(w.machine, prior));
        /* recover given a level with no recorded owner migrates nothing. */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        CHECK(crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the recovery without an owner") == 0 &&
              !strcmp(w.machine, value) && !strchr(w.trace, 'w') && crashJournalEmpty(&w));
    }
}

/* Case "the rollback record": the override a migration deletes is journaled
 * with the level found and put back with it by a rollback and by recovery;
 * an adoption already in place keeps its journal open through its explicit
 * level; the flushed phase "commit" is the commit point of a level journal;
 * and a malformed level journal changes nothing. */
static void ndis51RollbackRecordCases(void)
{
    static const char *const priors[] = { "-", "0", "1" }, *const values[] = { "0", "1" };
    static CrashWorld start, crashed, w;
    unsigned p;
    int entry, k, n, result, ok;
    for (p = 0; p < 6; ++p) {
        const char *prior = priors[p % 3], *value = values[p / 3];
        for (entry = 0; entry < 3; ++entry) {
            int adopt = entry > 0, command = entry ? HC_N51_ADOPT : HC_N51_RECOVER;
            crashWorldInit(&start, 0);
            if (entry == 1) CHECK(crashRunMachine(&start, NULL, HC_N51_ADOPT, "", -1, "the first adoption") == 0);
            strcpy(start.owner, entry == 0 ? "Owner" : entry == 1 ? "Ether" : "");
            strcpy(start.machine, prior);
            strcpy(adopt ? start.override : start.otherOverride, "1");
            start.machineWrites = 0;
            /* The delete takes effect, then its flush fails: both go back (1). */
            crashCopyWorld(&w, &start);
            w.failOverride = w.overrideChanges = 1;
            result = crashRunMachine(&w, value, command, "", -1, "the failed delete");
            ok = result == 1 && !strcmp(w.machine, prior) && !strcmp(adopt ? w.override : w.otherOverride, "1") &&
                 crashJournalEmpty(&w) && !strchr(w.trace, 'D');
            if (!ok)
                printf("case \"the rollback record\" (entry %d, prior %s, level %s, failed delete): result %d, "
                       "level %s, override %s/%s, trace %s\n", entry, prior, value, result, w.machine, w.override,
                       w.otherOverride, w.trace);
            CHECK(ok);
            /* An override that cannot be read: nothing changes. */
            crashCopyWorld(&w, &start);
            w.failOverrideRead = 1;
            result = crashRunMachine(&w, value, command, "", -1, "the unreadable override");
            CHECK(result == 1 && !strcmp(w.machine, prior) && !strchr(w.trace, 'M') && crashJournalEmpty(&w));
            /* A stop at every step, then a plain recovery: the override is
             * gone exactly when the level stands, else it is back. */
            crashCopyWorld(&w, &start);
            crashRunMachine(&w, value, command, "", -1, "the run to count");
            n = w.steps;
            for (k = 0; k < n; ++k) {
                const char *left;
                crashCopyWorld(&crashed, &start);
                crashRunMachine(&crashed, value, command, "", k, "the crashed run");
                crashCopyWorld(&w, &crashed);
                w.strayAllowed = 1;
                result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery");
                left = adopt ? w.override : w.otherOverride;
                {
                    /* Committed: the adoption stands, or the level journal's
                     * commit ('c') took effect before the stop. */
                    const char *stop = strchr(crashed.trace, '|'), *commit = strchr(crashed.trace, 'c');
                    int committed = entry == 2 ? crashClass(&w) == CRASH_COMPLETE :
                                    commit && (!stop || commit < stop);
                    ok = result == 0 && crashJournalEmpty(&w) && !w.unresolved &&
                         (committed ? !strcmp(left, "-") && !strcmp(w.machine, value) :
                          !strcmp(left, "1") && !strcmp(w.machine, prior));
                }
                if (!ok)
                    printf("case \"the rollback record\" (entry %d, prior %s, level %s, stop after step %d): "
                           "result %d, level %s, override %s, trace %s, recovery %s\n", entry, prior, value, k,
                           result, w.machine, left, crashed.trace, w.trace);
                CHECK(ok);
            }
        }
        /* An adoption already in place given an explicit level: its failure,
         * with or without effect, puts both back (1). */
        for (k = 0; k < 2; ++k) {
            crashWorldInit(&w, 0);
            CHECK(crashRunMachine(&w, NULL, HC_N51_ADOPT, "", -1, "the first adoption") == 0);
            strcpy(w.machine, prior);
            strcpy(w.override, "0");
            w.failVersion = 1;
            w.versionChanges = k;
            result = crashRunMachine(&w, value, HC_N51_ADOPT, "1", -1, "the failed explicit level");
            ok = result == 1 && !strcmp(w.machine, prior) && !strcmp(w.override, "0") && crashJournalEmpty(&w);
            if (!ok)
                printf("case \"the rollback record\" (explicit level %d, prior %s): result %d, level %s, override %s, "
                       "trace %s\n", k, prior, result, w.machine, w.override, w.trace);
            CHECK(ok);
        }
        crashWorldInit(&w, 0);
        CHECK(crashRunMachine(&w, NULL, HC_N51_ADOPT, "", -1, "the first adoption") == 0);
        strcpy(w.machine, prior);
        result = crashRunMachine(&w, value, HC_N51_ADOPT, "1", -1, "the explicit level");
        CHECK(result == 0 && !strcmp(w.machine, value) && !strcmp(w.override, "1") && crashJournalEmpty(&w) &&
              strchr(w.trace, 'V') && strchr(w.trace, 'V') < strrchr(w.trace, 'V'));
        /* The commit (phase "commit") cannot be written, with no effect:
         * the phase "revert" is written before anything is put back, then
         * both go back and the journal goes (1). */
        crashWorldInit(&w, 0);
        strcpy(w.owner, "Owner");
        strcpy(w.otherOverride, "1");
        strcpy(w.machine, prior);
        w.failWriteValue = "commit";
        result = crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the failed commit");
        ok = result == 1 && !strcmp(w.machine, prior) && !strcmp(w.otherOverride, "1") && crashJournalEmpty(&w) &&
             strchr(w.trace, 'r') && strchr(w.trace, 'r') < strrchr(w.trace, 'M');
        if (!ok) printf("case \"the rollback record\" (failed commit, prior %s): result %d, trace %s\n", prior, result,
                        w.trace);
        CHECK(ok);
        /* The commit takes effect and fails, and the rollback cannot be
         * recorded: nothing is put back (4); recovery reads the commit and
         * keeps both new values. */
        crashWorldInit(&w, 0);
        strcpy(w.owner, "Owner");
        strcpy(w.otherOverride, "1");
        strcpy(w.machine, prior);
        w.failWriteValue = "commit";
        w.failWriteChanges = w.failRewrite = 1;
        result = crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the commit whose rollback fails");
        ok = result == 4 && !strcmp(w.journal.phase, "commit") && *w.journal.prior && !strcmp(w.machine, value) &&
             !strcmp(w.otherOverride, "-");
        ok = ok && crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery") == 0 &&
             !strcmp(w.machine, value) && !strcmp(w.otherOverride, "-") && crashJournalEmpty(&w);
        if (!ok) printf("case \"the rollback record\" (rollback not recorded, prior %s): result %d, trace %s\n", prior,
                        result, w.trace);
        CHECK(ok);
        /* The rollback is recorded, the level goes back and the override's
         * put-back fails: 4 with the whole record; recovery puts both back. */
        crashWorldInit(&w, 0);
        strcpy(w.owner, "Owner");
        strcpy(w.otherOverride, "1");
        strcpy(w.machine, prior);
        w.failWriteValue = "commit";
        w.failOverrideWrite = 1;
        result = crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the rollback whose put-back fails");
        ok = result == 4 && !strcmp(w.journal.phase, "revert") && !strcmp(w.journal.prior + 2, "Owner") &&
             w.journal.prior[1] == '1';
        ok = ok && crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery") == 0 &&
             !strcmp(w.machine, prior) && !strcmp(w.otherOverride, "1") && crashJournalEmpty(&w);
        if (!ok) printf("case \"the rollback record\" (put-back fails, prior %s): result %d, trace %s\n", prior,
                        result, w.trace);
        CHECK(ok);
        /* A stop at every step of a run whose commit fails, without and with
         * effect, then a plain recovery: the pair is the new one or the one
         * found, never one of each. */
        for (k = 0; k < 2; ++k) {
            int stopAt;
            crashWorldInit(&start, 0);
            strcpy(start.owner, "Owner");
            strcpy(start.otherOverride, "1");
            strcpy(start.machine, prior);
            start.failWriteValue = "commit";
            start.failWriteChanges = k;
            crashCopyWorld(&w, &start);
            crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the run to count");
            n = w.steps;
            for (stopAt = 0; stopAt < n; ++stopAt) {
                crashCopyWorld(&crashed, &start);
                crashRunMachine(&crashed, value, HC_N51_RECOVER, "", stopAt, "the crashed run");
                crashCopyWorld(&w, &crashed);
                result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery");
                {
                    /* A journal left decides by its phase: "commit" keeps the
                     * new pair, "write" and "revert" put the found one back. */
                    int left = *crashed.journal.service != 0, commit = !strcmp(crashed.journal.phase, "commit");
                    ok = result == 0 && crashJournalEmpty(&w) &&
                         (((!left || !commit) && !strcmp(w.machine, prior) && !strcmp(w.otherOverride, "1")) ||
                          ((!left || commit) && !strcmp(w.machine, value) && !strcmp(w.otherOverride, "-")));
                }
                if (!ok)
                    printf("case \"the rollback record\" (failed commit %d, prior %s, stop after step %d): result %d, "
                           "level %s, override %s, trace %s, recovery %s\n", k, prior, stopAt, result, w.machine,
                           w.otherOverride, crashed.trace, w.trace);
                CHECK(ok);
            }
        }
        /* Live and durable phases differ: "commit" took effect and reached
         * the disk although its flush failed, "revert" took effect and did
         * not. Recovery reads "revert"; it must make that phase durable
         * before it puts anything back, so that a power loss at any step of
         * it (the live phase falls back to the durable one) never leaves
         * one value of each pair. */
        {
            static CrashWorld split;
            crashWorldInit(&split, 0);
            strcpy(split.owner, "Owner");
            strcpy(split.otherOverride, "1");
            strcpy(split.machine, prior);
            split.effectFail[0] = "commit";
            split.effectFail[1] = "revert";
            split.durableFail = "commit";
            result = crashRunMachine(&split, value, HC_N51_RECOVER, "", -1, "the commit and revert whose flushes fail");
            ok = result == 4 && !strcmp(split.journal.phase, "revert") && !strcmp(split.durablePhase, "commit") &&
                 !strcmp(split.machine, value) && !strcmp(split.otherOverride, "-");
            if (!ok) printf("case \"the rollback record\" (split phase, prior %s): result %d, trace %s\n", prior,
                            result, split.trace);
            CHECK(ok);
            crashCopyWorld(&w, &split);
            crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery to count");
            n = w.steps;
            for (k = 0; k < n; ++k) {
                crashCopyWorld(&crashed, &split);
                crashRunMachine(&crashed, NULL, HC_N51_RECOVER, "", k, "the recovery that loses power");
                strcpy(crashed.journal.phase, crashed.durablePhase);
                crashCopyWorld(&w, &crashed);
                result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery after it");
                {
                    /* The durable phase decides: "commit" keeps the new pair;
                     * otherwise (or once the journal went, after the put-backs)
                     * the pair found. */
                    int keep = *crashed.journal.service && !strcmp(crashed.journal.phase, "commit");
                    ok = result == 0 && crashJournalEmpty(&w) &&
                         !strcmp(w.machine, keep ? value : prior) && !strcmp(w.otherOverride, keep ? "-" : "1");
                }
                if (!ok)
                    printf("case \"the rollback record\" (split phase, prior %s, power lost after step %d): result %d, "
                           "level %s, override %s, trace %s, then %s\n", prior, k, result, w.machine,
                           w.otherOverride, crashed.trace, w.trace);
                CHECK(ok);
            }
            /* The phase cannot be made durable: 4 before any put-back. */
            crashCopyWorld(&w, &split);
            w.failWriteValue = "revert";
            result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery whose phase write fails");
            CHECK(result == 4 && !strchr(w.trace, 'M') && !strchr(w.trace, 'W') && !strcmp(w.machine, value) &&
                  *w.journal.service);
        }
        /* After the commit a value left is removed by the next transact; the
         * level stands (0). */
        crashWorldInit(&w, 0);
        strcpy(w.machine, prior);
        w.failClear = HC_N51_PENDING + 1;
        result = crashRunMachine(&w, value, HC_N51_RECOVER, "", -1, "the commit with a value left");
        ok = result == 0 && !strcmp(w.machine, value) && !strcmp(w.journal.phase, "commit") && *w.journal.service;
        ok = ok && crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "the recovery") == 0 &&
             !strcmp(w.machine, value) && crashJournalEmpty(&w);
        CHECK(ok);
        /* Malformed level journals: 4, nothing changed. */
        for (k = 0; k < 8; ++k) {
            /* 6: no record; 7: the old sentinel, now an ordinary name. */
            crashWorldInit(&w, 0);
            strcpy(w.machine, prior);
            strcpy(w.journal.service, k == 3 ? "Ether" : k == 7 ? "the machine-wide level" : hcNdis51LevelService);
            strcpy(w.journal.op, k == 4 ? "adopt" : "level");
            strcpy(w.journal.level, k == 1 ? "2" : value);
            strcpy(w.journal.phase, k == 0 ? "skip" : "write");
            strcpy(w.journal.prior, k == 2 ? "x." : k == 5 ? "0-" : k == 6 ? "" : "0.");
            result = crashRunMachine(&w, NULL, HC_N51_RECOVER, "", -1, "a malformed level journal");
            ok = result == 4 && !strcmp(w.machine, prior) && *w.journal.service && !strchr(w.trace, 'M');
            if (!ok)
                printf("case \"the rollback record\" (malformed %d, prior %s): result %d, level %s, trace %s\n", k,
                       prior, result, w.machine, w.trace);
            CHECK(ok);
        }
    }
}

/* Case "a service named like the level journal": the level journal's
 * service is outside the service-name syntax, so the journal of an ordinary
 * service named "the machine-wide level" recovers as any other. */
typedef struct { HcNdis51Journal journal; int enabled, settled; } NamedWorld;

static int namedRead(void *c, HcNdis51Journal *j) { *j = ((NamedWorld *)c)->journal; return 0; }
static int namedWrite(void *c, int field, const char *value)
{
    NamedWorld *w = c;
    char *values[] = { w->journal.op, w->journal.level, w->journal.phase, w->journal.copy,
                       w->journal.copyId, w->journal.service, w->journal.prior };
    strcpy(values[field], value ? value : "");
    return 0;
}
static int namedOwner(void *c, char *owner) { (void)c; *owner = 0; return 0; }
static int namedSettle(void *c, const char *name, const char *copy, const char *id, int release, int win2000)
{
    NamedWorld *w = c;
    (void)copy; (void)id; (void)release; (void)win2000;
    CHECK(!strcmp(name, "the machine-wide level"));
    ++w->settled;
    return 1;
}
static int namedDevices(void *c, const char *name, int enable)
{
    NamedWorld *w = c;
    CHECK(!strcmp(name, "the machine-wide level") && enable);
    ++w->enabled;
    return 0;
}

static void ndis51LevelNameCases(void)
{
    static NamedWorld w;
    HcNdis51TransactionOps ops;
    memset(&ops, 0, sizeof(ops));
    ops.context = &w;
    ops.readJournal = namedRead;
    ops.writeJournal = namedWrite;
    ops.readOwner = namedOwner;
    ops.settle = namedSettle;
    ops.devices = namedDevices;
    memset(&w, 0, sizeof(w));
    strcpy(w.journal.service, "the machine-wide level");
    strcpy(w.journal.op, "release");
    strcpy(w.journal.phase, "enable");
    CHECK(HcNdis51Transact(&ops, 1, HC_N51_RECOVER, "", "") == 0 && w.settled == 1 && w.enabled == 1 &&
          !*w.journal.service && !*w.journal.op);
    /* The level journal's own name is refused for a service. */
    {
        char path[512];
        CHECK(!HcNdis51VersionKey(path, hcNdis51LevelService, 0));
    }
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

#include "hostctl_ndis6_net_test.h"
#include "hostctl_ndis6_scan_test.h"
#define WK_N6_VALIDATE_REQUEST
#include "wkn6adopt_abi.h"

static void net6RequestTests(void)
{
    WkN6Request request = {0};
    CHECK(!wkN6RequestHeader(NULL));
    CHECK(!wkN6RequestHeader(&request));
    request.version = WK_N6_ABI_VERSION;
    request.size[0] = sizeof(request) & 255;
    request.size[1] = sizeof(request) >> 8;
    CHECK(wkN6RequestHeader(&request));
    request.size[0]--;
    CHECK(!wkN6RequestHeader(&request));
    request.size[0]++;
    request.version++;
    CHECK(!wkN6RequestHeader(&request));
    request.operation = WK_N6_INSTALL;
    strcpy(request.instance, "0007");
    CHECK(!wkN6RequestFields(&request));
    strcpy(request.identity, "Enum\\PCI\\NIC\\0");
    CHECK(!wkN6RequestFields(&request));
    strcpy(request.inf, "OEM7.INF");
    strcpy(request.section, "Install");
    CHECK(wkN6RequestFields(&request));
    request.fresh = 2;
    CHECK(!wkN6RequestFields(&request));
    request.fresh = 1;
    CHECK(wkN6RequestFields(&request));
    memset(request.section, 'x', sizeof(request.section));
    CHECK(!wkN6RequestFields(&request));
    request.operation = WK_N6_CAPTURE;
    CHECK(wkN6RequestFields(&request));
    request.operation = WK_N6_CANCEL;
    CHECK(wkN6RequestFields(&request));
    request.operation = WK_N6_END_UNDO;
    CHECK(wkN6RequestFields(&request));
    request.operation = 0;
    CHECK(!wkN6RequestFields(&request));
    request.operation = WK_N6_CANCEL;
    request.instance[3] = 'x';
    CHECK(!wkN6RequestFields(&request));
}

/* KIND: 0 the NDIS 6 companion, 1 the NDIS 5 one, 2 its Me form. */
static int net6ProbeOutput(const char *input, const char *output, int kind)
{
    unsigned char *vendor, *companion = NULL;
    char leaf[260];
    const char *why;
    unsigned long size;
    long length;
    int ok;
    FILE *file = fopen(input, "rb");
    if (!file) return 1;
    if (fseek(file, 0, SEEK_END) || (length = ftell(file)) < 0 ||
        strlen(hcPathLeaf(input)) + sizeof(hcNetCompanion) > sizeof(leaf) ||
        fseek(file, 0, SEEK_SET)) {
        fclose(file);
        return 1;
    }
    vendor = malloc(length ? (size_t)length : 1);
    if (vendor && fread(vendor, 1, (size_t)length, file) == (size_t)length) {
        sprintf(leaf, "%s%s", hcPathLeaf(input), hcNetCompanion);
        companion = kind ? HcNdis5Companion(vendor, (unsigned long)length, leaf, kind == 2, &size, &why) :
            HcNdis6Companion(vendor, (unsigned long)length, leaf, &size, &why);
        if (!companion) fprintf(stderr, "%s\n", why);
    }
    free(vendor);
    fclose(file);
    if (!companion) return 1;
    file = fopen(output, "wb");
    ok = file && fwrite(companion, 1, size, file) == size;
    if (file && fclose(file)) ok = 0;
    free(companion);
    return !ok;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "--ndis6-probe")) return net6ProbeOutput(argv[2], argv[3], 0);
    if (argc == 4 && !strcmp(argv[1], "--ndis5-probe")) return net6ProbeOutput(argv[2], argv[3], 1);
    if (argc == 5 && !strcmp(argv[1], "--ndis5-probe") && !strcmp(argv[2], "--me"))
        return net6ProbeOutput(argv[3], argv[4], 2);
    eventSaveCases();
    ndis6Command();
    {
        /* Route B's transaction under each scheme (record 0148, section 3.3). */
        int scheme;
        for (scheme = 0; scheme < HC_N6_SCHEMES; ++scheme) {
            net6TestKind(&hcN6Schemes[scheme]);
            net6Adoption();
            net6SharedAndCallable();
            net6RestartRecovery();
            net6JournalStates();
            net6PendingOwner();
            net6UninstallerView();
            net6ReviewRegressions();
            net6IntentCapacity();
        }
        net6TestKind(&hcN6Schemes[HC_N6_SCHEME_NDIS6]);
        net6Schemes();
        net6InfMatch();
        net6QueuedImage();
        net6RolledBackLeftovers();
        net6ReclaimReferences();
    }
    net6RequestTests();
    net6ScanTests();
    {
        char key[512];
        const char *value;
        size_t parent = 0;
        CHECK(HcNdis6ImageKey(key, "WKWLTEST", 5, 0, 0, &value, &parent));
        CHECK(!strcmp(key, "System\\CurrentControlSet\\Services\\WKWLTEST\\Parameters"));
        CHECK(parent == strlen("System\\CurrentControlSet\\Services\\WKWLTEST") &&
            key[parent] == '\\' && !strcmp(key + parent + 1, "Parameters"));
        CHECK(!strcmp(value, "WkNdis6Image"));
        CHECK(HcNdis6ImageKey(key, "WKWLTEST", 3, 0, 0, &value, &parent));
        CHECK(!strcmp(key, "System\\CurrentControlSet\\Services\\WDMHOST\\Drivers\\WKWLTEST") &&
            !strcmp(value, "ImagePath") && !parent);
        CHECK(HcNdis6ImageKey(key, "0007", 4, 1, 1, &value, &parent));
        CHECK(!strcmp(key, "System\\CurrentControlSet\\Services\\Class\\Net\\0007") &&
            !strcmp(value, "NTMPDriver") && !parent);
        CHECK(!HcNdis6ImageKey(key, "a\\b", 5, 0, 0, &value, &parent));
    }
    imports();
    probeCases();
    wdm120Key();
    debugFilterCases();
    ndis51ReleaseReportCrash();
    ndis51ElsewhereCases();
    ndis51UndoCrash();
    ndis51MachineLevel();
    ndis51MachineWriteCases();
    ndis51RollbackRecordCases();
    ndis51LevelNameCases();
    /* Present but empty Pending and Prior are malformed; absent ones and
     * other empty fields are not (record 0044). */
    CHECK(!HcNdis51JournalValueValid(HC_N51_PENDING, "") && !HcNdis51JournalValueValid(HC_N51_PRIOR, ""));
    CHECK(HcNdis51JournalValueValid(HC_N51_PENDING, "Ether") && HcNdis51JournalValueValid(HC_N51_PRIOR, "0."));
    CHECK(HcNdis51JournalValueValid(HC_N51_COPY, "") && HcNdis51JournalValueValid(HC_N51_LEVEL, ""));
    wdmApproximateChoices();
    wdm120PlacedCases();
    wdm120MarkCases();
    wdm120Interleave();
    foreignImports();
    placement();
    dataPlacement();
    adoption();
    adoptionNoCopy();
    adoptionNeedsUsbd();
    ndis51StubCopies();
    ndis51DevicesCases();
    ndis51InvalidTransactionInputs();
    ndis51TransactionCases();
    ndis51CrashInjection();
    ndis51CrashRollbackFailed();
    ndis51CompleteBindingChecks();
    ndis51UninstallCases();
    ndis51XpRealSettle();
    ndis51UninstallReal();
    ndis51CopyIdentityCases();
    ndis51CrashCopyIdentity();
    ndis51OwnershipTokenCases();
    wdm120ContentOnlyRelease();
    ndis51NativeTransactionCases();
    ndis51UsbdTransaction();
    nativeStubCopyCases();
    stubTokenOutcomeCases();
    wdm120CopyRecordCases();
    netAdoption();
    n95EligibilityCases();
    n95TransactionCases();
    n95StaleCases();
    n95UnusableCases();
    n95LeftoverCases();
    n95ListCases();
    n95UnansweredScan();
    companionBounds();
    wdm120Adoption();
    wdm120StubCopies();
    stubCopyRelease(0);
    stubCopyRelease(1);
    wdm600Adoption();
    wdmImportCases();
    wdmKmdfAdoption();
    wdm600InUse();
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
    kmdfCommandCases();
    fakeRecoveryCases();
    fakeLegacyLedger();
    fakeTraceProof();
    fakeInterruptedCommands();
    kmdfRegistration();
    kmdfRecovery();
    midiRegistration();
    midiMapping();
    midiInstaller();
    removeInfSettings();
    oldStub();
    nativeImages();
    nativeDependencies();
    fileSystemServices();
    nativeLoaded();
    nativeModuleListLayout();
    nativeModuleList();
    nativeModuleFolders();
    nativeNextStart();
    nativeScan();
    infParseCases();
    infDataCases();
    infHeldCases();
    infLongFile();
    source(argc > 1 ? argv[1] : "qa/hostctl.c");
    printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
