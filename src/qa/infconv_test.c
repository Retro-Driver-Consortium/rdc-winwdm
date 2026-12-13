/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "infconv/infconv_core.h"
#include "../include/wkn6imports.h"
#include "../rt/rtsha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <time.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define N "\r\n"
#define HEADER_FOR(system) "; Converted by RDC INF Converter for " system \
                           "; see INFCONV.TXT." N
#define HEADER HEADER_FOR("Windows XP x86")
#define BASIC "[Version]" N "Signature = \"$Windows NT$\"" N \
              "[Manufacturer]" N "Vendor = Models" N \
              "[Models]" N "Device = Install,USB\\VID_0001" N "[Install]" N

typedef struct {
    char *path;
    unsigned char *data;
    size_t size;
    int dir;
} Item;

#define WKN6_FIXTURE_LOADER "W6E6P6U6.SYS"
#define WKN6_FIXTURE_SERVICE "rdcwkn6_c24378c616ed078a6b9cf73f8c8ef22c_a5f72ce30d0bbc7f"

typedef struct {
    Item files[256];
    size_t count;
    char console[16384];
    size_t console_n;
    const char *system;
    int x64;
    unsigned long build;
    int system_calls, export_calls, write_limit, details, cyrillic;
    unsigned char loader[1536];
    int no_driver, driver_result, driver_reads, driver_releases;
    int installed_loader, check_image_user, image_user_calls, write_calls;
    const char *image_owner;
    /* A folder replaced by a link the moment the run creates it: from then
     * on link_from names link_to, as a junction would. */
    const char *link_from, *link_to;
    int linked;
    /* swap_on_write: link_from is swapped for the link at the first write
     * under it, after the run resolved the path, unless the run holds
     * link_from (link_held, set by pin). */
    int swap_on_write, link_held;
    /* absolute() fails under this path, as an unresolvable alias does. */
    const char *unresolved;
    /* pin fails under this path; no_pin leaves the callback out. */
    const char *pin_fail;
    int no_pin;
    /* Reads of one path, to count how often a probe opens an image. */
    const char *count_path;
    int reads;
    /* The pins, unpins and removals in order. */
    char trace[4096];
} Fs;

static unsigned checks, errors;
static const char *dp_name(const char *base, const char *role);
/* "[name]" and ",name" around a generated name, for the checks. */
static char wrapped[4][64];
static const char *header_of(const char *name)
{
    static int next;
    char *out = wrapped[next++ & 3];
    sprintf(out, "[%s]", name);
    return out;
}

#define CHECK(label, expr) do { \
    ++checks; \
    if (!(expr)) { \
        ++errors; \
        fprintf(stderr, "%s (line %d)\n", label, __LINE__); \
    } \
} while (0)

static char *dupstr(const char *s)
{
    char *d = malloc(strlen(s) + 1);
    if (!d)
        abort();
    return strcpy(d, s);
}

static Item *find(Fs *fs, const char *path)
{
    size_t i;
    for (i = 0; i < fs->count; ++i)
        if (!strcasecmp(fs->files[i].path, path))
            return fs->files + i;
    return NULL;
}

/* 1 when path is base or lies under it. */
static int under(const char *base, const char *path)
{
    size_t n = base ? strlen(base) : 0;
    return n && !strncasecmp(base, path, n) && (!path[n] || path[n] == '/');
}

/* The path the fake's link makes of path. */
static const char *through(Fs *fs, const char *path, char *buf, size_t cap)
{
    if (!fs->linked || !under(fs->link_from, path) ||
        strlen(fs->link_to) + strlen(path) >= cap)
        return path;
    strcpy(buf, fs->link_to);
    strcat(buf, path + strlen(fs->link_from));
    return buf;
}

static void trace(Fs *fs, const char *a, const char *b)
{
    size_t n = strlen(fs->trace);
    if (n + strlen(a) + strlen(b) + 2 < sizeof(fs->trace))
        sprintf(fs->trace + n, "%s%s;", a, b);
}

static void item(Fs *fs, const char *path, const void *data, size_t n)
{
    Item *f;
    if (fs->count == COUNT(fs->files) || find(fs, path))
        abort();
    f = fs->files + fs->count++;
    f->path = dupstr(path);
    f->dir = data == NULL;
    f->size = n;
    f->data = malloc(n + 1);
    if (!f->data)
        abort();
    if (n)
        memcpy(f->data, data, n);
    f->data[n] = 0;
}

static void string_file(Fs *fs, const char *name, const char *text)
{
    item(fs, name, text, strlen(text));
}

static void setup(Fs *fs)
{
    memset(fs, 0, sizeof(*fs));
    fs->system = "xp";
    fs->build = 2600;
    fs->write_limit = -1;
    item(fs, "/", NULL, 0);
    item(fs, "/in", NULL, 0);
}

static void clear(Fs *fs)
{
    size_t i;
    for (i = 0; i < fs->count; ++i) {
        free(fs->files[i].path);
        free(fs->files[i].data);
    }
}

static int read_file(void *ctx, const char *path, const unsigned char **p, size_t *n)
{
    Fs *fs = ctx;
    char buf[512];
    Item *f = find(fs, through(fs, path, buf, sizeof(buf)));
    if (fs->count_path && !strcasecmp(path, fs->count_path))
        ++fs->reads;
    if (!f)
        return 0;
    if (f->dir)
        return -1;
    *p = f->data;
    *n = f->size;
    return 1;
}

static int read_driver(void *ctx, const char *leaf, const unsigned char **p, size_t *n)
{
    Fs *fs = ctx;
    if (!p) {
        CHECK("WKN6 checks the generated leaf in the drivers folder",
              !n && !strcmp(leaf, WKN6_FIXTURE_LOADER));
        return fs->installed_loader;
    }
    CHECK("WKN6 asks for the system loader", !strcmp(leaf, "WKN6.SYS"));
    ++fs->driver_reads;
    if (fs->driver_result == 1) {
        *p = fs->loader;
        *n = sizeof(fs->loader);
    }
    return fs->driver_result;
}

static int image_user(void *ctx, const char *leaf, const char *service)
{
    Fs *fs = ctx;
    ++fs->image_user_calls;
    CHECK("WKN6 checks ownership of the generated loader for the generated service",
          !strcmp(leaf, WKN6_FIXTURE_LOADER) && !strcmp(service, WKN6_FIXTURE_SERVICE));
    return fs->image_owner ? strcmp(fs->image_owner, service) != 0 : -1;
}

static void release(void *ctx, const unsigned char *p)
{
    Fs *fs = ctx;
    if (p == fs->loader)
        ++fs->driver_releases;
}

static int write_file(void *ctx, const char *path, const void *p, size_t n)
{
    Fs *fs = ctx;
    size_t length = strlen(path);
    /* The limit stands for a failing disk under the package, not the log. */
    int log = length >= 11 && !strcmp(path + length - 11, "INFCONV.LOG");
    char buf[512];
    ++fs->write_calls;
    if (fs->swap_on_write && !fs->linked && !fs->link_held && under(fs->link_from, path)) {
        if (!find(fs, fs->link_to))
            item(fs, fs->link_to, NULL, 0);
        fs->linked = 1;
    }
    path = through(fs, path, buf, sizeof(buf));
    if (find(fs, path) || (fs->write_limit == 0 && !log))
        return 0;
    if (fs->write_limit > 0 && !log)
        --fs->write_limit;
    item(fs, path, p, n);
    return 1;
}

static int list(void *ctx, const char *path, InfConvVisit visit, void *arg)
{
    Fs *fs = ctx;
    char buf[512];
    Item *f = find(fs, path = through(fs, path, buf, sizeof(buf)));
    size_t i, n = strlen(path);
    const char *child;
    if (!f || !f->dir)
        return 0;
    for (i = 0; i < fs->count; ++i) {
        child = fs->files[i].path;
        if (strncasecmp(child, path, n) || child[n] != '/')
            continue;
        child += n + 1;
        if (*child && !strchr(child, '/') && !visit(arg, child, fs->files[i].dir))
            return 0;
    }
    return 1;
}

static int mkdir_path(void *ctx, const char *path)
{
    Fs *fs = ctx;
    char buf[512];
    /* Created, then swapped for a link before the run writes into it. */
    if (fs->link_from && !strcasecmp(path, fs->link_from) && !fs->linked) {
        if (!find(fs, fs->link_to))
            item(fs, fs->link_to, NULL, 0);
        fs->linked = 1;
        return 1;
    }
    item(fs, through(fs, path, buf, sizeof(buf)), NULL, 0);
    return 1;
}

static int exists(void *ctx, const char *path)
{
    Fs *fs = ctx;
    char buf[512];
    return find(fs, through(fs, path, buf, sizeof(buf))) != NULL;
}

static int remove_path(void *ctx, const char *path, int folder)
{
    Fs *fs = ctx;
    char buf[512];
    Item *f;
    trace(fs, "rm ", path);
    /* Removing the link removes the link, not its target. */
    if (folder && fs->linked && !strcasecmp(path, fs->link_from)) {
        fs->linked = 0;
        return 1;
    }
    f = find(fs, through(fs, path, buf, sizeof(buf)));
    if (!f || f->dir != folder)
        return 0;
    free(f->path);
    free(f->data);
    *f = fs->files[--fs->count];
    return 1;
}

static char *absolute(void *ctx, const char *path)
{
    Fs *fs = ctx;
    char *out = malloc(strlen(path) + 512), *p, *q, buf[512];
    const char *real;
    if (!out)
        abort();
    q = out;
    *q++ = '/';
    while (*path) {
        while (*path == '/' || *path == '\\')
            ++path;
        p = q;
        while (*path && *path != '/' && *path != '\\')
            *q++ = *path++;
        if (q == p)
            break;
        if (q - p == 1 && *p == '.') {
            q = p;
        } else if (q - p == 2 && p[0] == '.' && p[1] == '.') {
            q = p;
            if (q > out + 1)
                --q;
            while (q > out + 1 && q[-1] != '/')
                --q;
        } else {
            *q++ = '/';
        }
    }
    if (q > out + 1 && q[-1] == '/')
        --q;
    *q = 0;
    if (under(fs->unresolved, out)) {
        free(out);
        return NULL;
    }
    real = through(fs, out, buf, sizeof(buf));
    if (real != out)
        strcpy(out, real);
    return out;
}

static int pin(void *ctx, const char *path)
{
    Fs *fs = ctx;
    Item *f = find(fs, path);
    trace(fs, "pin ", path);
    if (under(fs->pin_fail, path))
        return -1;
    if (fs->linked && !strcasecmp(path, fs->link_from))
        return 0;
    if (f && f->dir && fs->link_from && !strcasecmp(path, fs->link_from))
        fs->link_held = 1;
    return !f ? -1 : f->dir;
}

static void unpin(void *ctx)
{
    Fs *fs = ctx;
    trace(fs, "unpin", "");
    /* Released: from now on the folder may be swapped. */
    fs->link_held = 0;
}

static const char *system_id(void *ctx, int *x64, unsigned long *build)
{
    Fs *fs = ctx;
    ++fs->system_calls;
    *x64 = fs->x64;
    *build = fs->build;
    return fs->system;
}

static int exports(void *ctx, const char *module, const char *name)
{
    Fs *fs = ctx;
    ++fs->export_calls;
    if (!strcmp(module, "live.sys"))
        return strcmp(name, "#17") == 0 || strcmp(name, "Actual") == 0;
    return -1;
}

static unsigned language(void *ctx)
{
    (void)ctx;
    return 0x0409;
}

static int ansi(void *ctx, const unsigned short *s, size_t n, char *out,
                size_t cap, size_t *size, int *loss)
{
    size_t i;
    unsigned c;
    static const unsigned short cp1252[] = {
        0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
        0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,
        0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
        0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178
    };
    (void)ctx;
    if (out && cap < n)
        return 0;
    *size = n;
    *loss = 0;
    for (i = 0; i < n; ++i) {
        c = s[i];
        if ((c >= 0x80 && c < 0xa0) || c > 0xff) {
            size_t j;
            for (j = 0; j < COUNT(cp1252) && cp1252[j] != c; ++j)
                ;
            if (j < COUNT(cp1252)) {
                c = 0x80 + (unsigned)j;
            } else {
                c = '?';
                *loss = 1;
            }
        }
        if (out)
            out[i] = (char)c;
    }
    return 1;
}

static int sysinfo(void *ctx, InfConvSystem *s)
{
    Fs *fs = ctx;
    if (!fs->details)
        return 0;
    s->major = 5;
    s->minor = 1;
    s->build = 2600;
    s->platform = 2;
    s->x64 = 0;
    s->language = 0x0409;
    s->codepage = 1252;
    s->extra = "Service Pack 3";
    return 1;
}

/* A code page of the test's own: Latin-1, but 0xC0 is U+0416. */
static int unicode(void *ctx, const char *s, size_t n, unsigned short *dst,
                   size_t cap, size_t *count)
{
    size_t i;
    (void)ctx;
    *count = n;
    if (dst && cap < n)
        return 0;
    for (i = 0; dst && i < n; ++i)
        dst[i] = (unsigned char)s[i] == 0xc0 ? 0x416 : (unsigned char)s[i];
    return 1;
}

static void output(void *ctx, const char *text)
{
    Fs *fs = ctx;
    size_t n = strlen(text);
    if (n >= sizeof(fs->console) - fs->console_n)
        n = sizeof(fs->console) - fs->console_n - 1;
    memcpy(fs->console + fs->console_n, text, n);
    fs->console_n += n;
    fs->console[fs->console_n] = 0;
}

static int run(Fs *fs, const InfConvCatalog *cat, char **missing,
               int argc, const char *const *argv)
{
    InfConvIO io = {0};
    io.context = fs;
    io.read = read_file;
    io.release = release;
    io.write = write_file;
    io.list = list;
    io.mkdir = mkdir_path;
    io.exists = exists;
    io.remove = remove_path;
    io.absolute = absolute;
    io.system = system_id;
    io.exports = exports;
    io.language = language;
    io.ansi = ansi;
    io.output = output;
    io.catalog = cat;
    io.sysinfo = sysinfo;
    io.unicode = fs->cyrillic ? unicode : NULL;
    io.pin = fs->no_pin ? NULL : pin;
    io.unpin = fs->no_pin ? NULL : unpin;
    io.driver = fs->no_driver ? NULL : read_driver;
    io.image_user = fs->check_image_user ? image_user : NULL;
    return InfConvRun(argc, argv, &io, missing);
}

static int target(Fs *fs, const char *os, const char *arch)
{
    const char *args[] = {"infconvc", "/in", "/os", os, "/arch", arch, "/out", "/out"};
    return run(fs, NULL, NULL, COUNT(args), args);
}

static const char *text(Fs *fs, const char *path)
{
    Item *f = find(fs, path);
    return f ? (const char *)f->data : "";
}

static const char *inf(Fs *fs)
{
    return text(fs, "/out/dev.inf");
}

static const char *report(Fs *fs)
{
    return text(fs, "/out/INFCONV.TXT");
}

static void same(Fs *fs, const char *path, const void *bytes, size_t size,
                 const char *label)
{
    Item *f = find(fs, path);
    CHECK(label, f && f->size == size && !memcmp(f->data, bytes, size));
    if (f && getenv("INFCONV_TEST_SHOW") && (f->size != size || memcmp(f->data, bytes, size)))
        fprintf(stderr, "--- %s is:\n%.*s\n---\n", path, (int)f->size, f->data);
}

static void utf16(Fs *fs, const char *path, const char *ascii)
{
    size_t i, n = strlen(ascii);
    unsigned char *data = malloc(2 * n + 2);
    if (!data)
        abort();
    data[0] = 0xff;
    data[1] = 0xfe;
    for (i = 0; i < n; ++i) {
        unsigned c = (unsigned char)ascii[i];
        unsigned u = c == 1 ? 0x20ac : c == 2 ? 0x4e2d : c;
        data[2 + 2 * i] = (unsigned char)u;
        data[3 + 2 * i] = (unsigned char)(u >> 8);
    }
    item(fs, path, data, 2 * n + 2);
    free(data);
}

static void reading(void)
{
    Fs fs;
    const char fixture[] =
        "ignored preamble\n[Version]\rSignature = \"$Windows NT$\" ; comment\r\n"
        "DriverVer = %FixtureVersion%\r[Manufacturer];junk\nVendor = Models\r"
        "[Models]\nDevice = Install,\"USB\\VID_0001\" ; trailing\r"
        "[Install]\rCopyFiles = @\"comma,name;100%%.txt\",\\ ; continue\n"
        "   @%Other%\r[install]\nKeep = \"a\"\";b=c,d\" ; trailing\n"
        "[OtherSystem]\nSkip = 1\n[Strings]\nOther = other.txt\r";
    const char expected[] = HEADER
        N "[Version]" N "Signature = \"$Windows NT$\"" N
        "DriverVer = %FixtureVersion%" N
        N "[Manufacturer]" N "Vendor = Models" N
        N "[Models]" N "Device = Install,\"USB\\VID_0001\"" N
        N "[Install]" N "CopyFiles = @\"comma,name;100%%.txt\",@%Other%" N
        "Keep = \"a\"\";b=c,d\"" N
        N "[Strings]" N "Other = other.txt" N;
    const char expected_report[] =
        "RDC INF Converter conversion report" N "Target: xp" N "Architecture: x86" N
        "This target warns about the unsigned package and installs if accepted." N
        "I7 Names looked up at run time are not checked." N
        "INF: dev.inf" N "S2/S3 models: Models" N "Model lines: 1" N
        "P7 SHA-256 ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb  comma,name;100%.txt" N
        "P7 SHA-256 3e23e8160039594a33894f6564e1b1348bbd7a0088d42c4acb73eeaed59c009d  other.txt" N;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", fixture);
    string_file(&fs, "/in/comma,name;100%.txt", "a");
    string_file(&fs, "/in/other.txt", "b");
    CHECK("R1-R8 conversion", target(&fs, "xp", "x86") == 0);
    same(&fs, "/out/dev.inf", expected, sizeof(expected) - 1, "R2-R8/W4 exact INF");
    same(&fs, "/out/INFCONV.TXT", expected_report, sizeof(expected_report) - 1,
         "R2-R8/P7 exact report");
    CHECK("R5 files evaluated", find(&fs, "/out/comma,name;100%.txt") &&
          find(&fs, "/out/other.txt"));
    clear(&fs);

    setup(&fs);
    utf16(&fs, "/in/dev.inf", BASIC
          "CopyFiles = @%Demo%" N
          "[Strings]" N "Demo = original.txt" N "Money = \1" N "Loss = \2" N
          "[Strings.0409]" N "Demo = locale.txt" N "Loss = \2" N);
    string_file(&fs, "/in/original.txt", "a");
    string_file(&fs, "/in/locale.txt", "b");
    CHECK("R1/W17 return", target(&fs, "w98se", "x86") == 0);
    CHECK("W17 neutral strings evaluate and are written in ASCII",
          find(&fs, "/out/original.txt") && !find(&fs, "/out/locale.txt") &&
          strstr(inf(&fs), "[Strings]" N "Demo = original.txt" N "Money = ?" N "Loss = ?" N));
    CHECK("W17 language section dropped", !strstr(inf(&fs), "[Strings.0409]") &&
          strstr(report(&fs), "W17 language section not written: Strings.0409" N));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", "\xef\xbb\xbf" BASIC);
    CHECK("R1 UTF-8 BOM read, W17 written without it", target(&fs, "xp", "x86") == 0 &&
          !memcmp(inf(&fs), HEADER, sizeof(HEADER) - 1));
    clear(&fs);

    setup(&fs);
    utf16(&fs, "/in/dev.inf", BASIC "CopyFiles = @%File%,@%Other%" N
          "[Strings]" N "File = fallback.txt" N "Other = other.txt" N
          "[Strings.0009]" N "File = Euro\1.txt" N);
    string_file(&fs, "/in/Euro\x80.txt", "code page");
    string_file(&fs, "/in/other.txt", "neutral");
    {
        const char *args[] = {"infconvc", "/in", "/os", "xp", "/out", "/out", "/unicode"};
        CHECK("W17 /unicode: language section, neutral fallback and ANSI file lookup",
              run(&fs, NULL, NULL, COUNT(args), args) == 0 &&
              find(&fs, "/out/Euro\x80.txt") && find(&fs, "/out/other.txt") &&
              strstr(report(&fs), "Euro\\x80.txt"));
    }
    clear(&fs);
}

/* An INF from UTF-8 source text in one of the forms R1 reads. */
enum { U16_BOM, U16_PLAIN, U8_BOM, CP1252 };

static void encoded(Fs *fs, const char *path, int form, const char *text)
{
    unsigned char *data = malloc(4 * strlen(text) + 4);
    const unsigned char *p = (const unsigned char *)text;
    size_t n = 0;
    unsigned long ch;
    if (!data)
        abort();
    if (form == U16_BOM) {
        data[n++] = 0xff;
        data[n++] = 0xfe;
    } else if (form == U8_BOM) {
        memcpy(data, "\xef\xbb\xbf", 3);
        n = 3;
    }
    while (*p) {
        if (form == U8_BOM) {
            data[n++] = *p++;
            continue;
        }
        ch = *p++;
        if (ch >= 0xf0) {
            ch = (ch & 7) << 18 | (unsigned long)(p[0] & 63) << 12 | (p[1] & 63) << 6 | (p[2] & 63);
            p += 3;
        } else if (ch >= 0xe0) {
            ch = (ch & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63);
            p += 2;
        } else if (ch >= 0xc0) {
            ch = (ch & 31) << 6 | (p[0] & 63);
            p += 1;
        }
        if (form == CP1252) {
            static const unsigned short high[] = {0x2122, 0x2018, 0x2019, 0x201c, 0x201d, 0x2013};
            static const unsigned char byte[] = {0x99, 0x91, 0x92, 0x93, 0x94, 0x96};
            size_t i;
            for (i = 0; i < COUNT(high) && high[i] != ch; ++i)
                ;
            data[n++] = i < COUNT(high) ? byte[i] : ch < 0x100 ? (unsigned char)ch : 0x81;
            continue;
        }
        if (ch >= 0x10000) {
            ch -= 0x10000;
            data[n++] = (unsigned char)(0xd800 + (ch >> 10));
            data[n++] = (unsigned char)((0xd800 + (ch >> 10)) >> 8);
            ch = 0xdc00 + (ch & 1023);
        }
        data[n++] = (unsigned char)ch;
        data[n++] = (unsigned char)(ch >> 8);
    }
    item(fs, path, data, n);
    free(data);
}

static size_t occurrences(const char *text, const char *what)
{
    size_t n = 0;
    while ((text = strstr(text, what)) != NULL) {
        ++n;
        ++text;
    }
    return n;
}

/* R1 in each form, R2 with each line end, and W17's replacement table. */
static void encodings(void)
{
    static const char *const forms[] = {"UTF-16LE with BOM", "UTF-16LE without BOM",
                                        "UTF-8 with BOM", "ANSI"};
    static const char *const ends[] = {N, "\n", "\r"};
    const char *body =
        "[Version]@Signature = \"$Windows NT$\"@[Manufacturer]@Vendor = Models@"
        "[Models]@Device = Install,USB\\VID_0001@[Install]@[Strings]@"
        "Reg = \"Maker\xc2\xae Net\xe2\x84\xa2 \xc2\xa9 Caf\xc3\xa9 \xe2\x80\x9cq\xe2\x80\x9d\"@"
        "Plain = A\xe2\x80\x93" "B\xc2\xa0" "C \xe2\x80\x98s\xe2\x80\x99 \xe2\x80\x9c" "d\xe2\x80\x9d@"
        "Other = \xe4\xb8\xad\xf0\x9f\x98\x80@[Strings.0407]@Reg = German@";
    const char *expected = "[Strings]" N
        "Reg = \"Maker(R) Net(TM) (C) Cafe \"\"q\"\"\"" N
        "Plain = A-B C 's' 'd'" N;
    char source[1024], label[96], log[160];
    size_t form, end, i;
    Fs fs;
    for (form = 0; form < COUNT(forms); ++form) {
        for (end = 0; end < (form ? 1 : COUNT(ends)); ++end) {
            char *p = source;
            for (i = 0; body[i]; ++i) {
                if (body[i] == '@') {
                    strcpy(p, ends[end]);
                    p += strlen(ends[end]);
                } else {
                    *p++ = body[i];
                }
            }
            *p = 0;
            setup(&fs);
            encoded(&fs, "/in/dev.inf", (int)form, source);
            sprintf(label, "R1/W17 %s, line end %u", forms[form], (unsigned)end);
            CHECK(label, target(&fs, "xp", "x86") == 0);
            CHECK(label, strstr(inf(&fs), expected) != NULL);
            CHECK("W17 non-Latin text and a surrogate pair",
                  strstr(inf(&fs), "Other = ??" N) &&
                  occurrences(report(&fs), "U+1F600 -> ?") == (form == 3 ? 0u : 1u));
            CHECK("W17 replacement listed with section, line and code point",
                  strstr(report(&fs), "W17 [Strings] line 9 U+00AE -> (R)" N) &&
                  strstr(report(&fs), "W17 [Strings] line 9 U+2122 -> (TM)" N) &&
                  strstr(report(&fs), "W17 [Strings] line 9 U+00A9 -> (C)" N) &&
                  strstr(report(&fs), "W17 [Strings] line 9 U+00E9 -> e" N) &&
                  strstr(report(&fs), "W17 [Strings] line 9 U+201C -> \"\"" N) &&
                  strstr(report(&fs), "W17 [Strings] line 10 U+201C -> '" N) &&
                  strstr(report(&fs), "W17 [Strings] line 10 U+2013 -> -" N) &&
                  strstr(report(&fs), "W17 [Strings] line 10 U+00A0 ->  " N));
            CHECK("W17 log lists each replacement",
                  strstr(text(&fs, "/out/INFCONV.LOG"),
                         "rule: W17 dev.inf [Strings] line 9: U+00AE -> (R) | plain ASCII form" N));
            sprintf(log, "encoding %s" N, forms[form]);
            CHECK("R1 encoding logged", strstr(text(&fs, "/out/INFCONV.LOG"), log) != NULL);
            CHECK("W17 language section dropped", !strstr(inf(&fs), "German") &&
                  !strstr(inf(&fs), "Strings.0407"));
            for (i = 0; i < strlen(inf(&fs)); ++i)
                if ((unsigned char)inf(&fs)[i] > 126)
                    break;
            CHECK("W17 output is plain ASCII", i == strlen(inf(&fs)));
            clear(&fs);
        }
    }

    /* The running system's code page through the callback, not 1252. */
    setup(&fs);
    fs.cyrillic = 1;
    string_file(&fs, "/in/dev.inf", BASIC "[Strings]" N "Name = \xc0\xe9" N);
    CHECK("R1 ANSI through the system's code page", target(&fs, "xp", "x86") == 0 &&
          strstr(inf(&fs), "Name = ?e" N) &&
          strstr(report(&fs), "W17 [Strings] line 9 U+0416 -> ?" N));
    clear(&fs);

    /* A NUL ends the text; a lone surrogate is one '?'. */
    setup(&fs);
    {
        static const unsigned char tail[] = {
            'X', 0, ' ', 0, '=', 0, ' ', 0, 0x00, 0xd8, 'a', 0, '\r', 0, '\n', 0,
            0, 0, '[', 0, 'J', 0, ']', 0};
        unsigned char data[1024];
        size_t n = 2, j;
        const char *head = BASIC "[Strings]" N;
        data[0] = 0xff;
        data[1] = 0xfe;
        for (j = 0; head[j]; ++j) {
            data[n++] = (unsigned char)head[j];
            data[n++] = 0;
        }
        memcpy(data + n, tail, sizeof(tail));
        item(&fs, "/in/dev.inf", data, n + sizeof(tail));
    }
    CHECK("R1 NUL and lone surrogate", target(&fs, "xp", "x86") == 3 &&
          strstr(inf(&fs), "X = ?a" N) && !strstr(inf(&fs), "[J]") &&
          strstr(report(&fs), "U+FFFD -> ?") &&
          strstr(report(&fs), "R1 text ends at a NUL character: dev.inf"));
    clear(&fs);
}

static void strings_sections(void)
{
    static const struct {
        const char *sections, *kept, *dropped;
    } cases[] = {
        {"[Strings.0407]" N "File = de.txt" N "[Strings.0409]" N "File = en.txt" N,
         "en.txt", "de.txt"},
        {"[Strings.0407]" N "File = de.txt" N "[Strings.0809]" N "File = en.txt" N,
         "en.txt", "de.txt"},
        {"[Strings.0407]" N "File = de.txt" N "[Strings.0411]" N "File = ja.txt" N,
         "de.txt", "ja.txt"}
    };
    char buffer[512], expect[64];
    size_t i;
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles = @%File%" N
                "[Strings.+409]" N "File = de.txt" N "[Strings.0411]" N "File = ja.txt" N);
    string_file(&fs, "/in/de.txt", "de");
    string_file(&fs, "/in/ja.txt", "ja");
    CHECK("W17 a language suffix is exactly four hexadecimal digits",
          target(&fs, "w2k", "x86") == 0 && find(&fs, "/out/ja.txt") && !find(&fs, "/out/de.txt"));
    clear(&fs);
    setup(&fs);
    {
        unsigned char odd[64];
        size_t n = 2, j;
        const char *head = "[Version]\r\n";
        odd[0] = 0xff;
        odd[1] = 0xfe;
        for (j = 0; head[j]; ++j) {
            odd[n++] = (unsigned char)head[j];
            odd[n++] = 0;
        }
        odd[n++] = 'A';
        item(&fs, "/in/dev.inf", odd, n);
    }
    CHECK("R1 an odd UTF-16 byte is reported", target(&fs, "xp", "x86") == 2 &&
          strstr(fs.console, "R1 odd last byte of a UTF-16 INF ignored: dev.inf"));
    clear(&fs);
    for (i = 0; i < COUNT(cases); ++i) {
        setup(&fs);
        sprintf(buffer, "%sCopyFiles = @%%File%%" N "%s", BASIC, cases[i].sections);
        string_file(&fs, "/in/dev.inf", buffer);
        string_file(&fs, "/in/de.txt", "de");
        string_file(&fs, "/in/en.txt", "en");
        string_file(&fs, "/in/ja.txt", "ja");
        sprintf(expect, "[Strings]" N "File = %s" N, cases[i].kept);
        CHECK("W17 one language section written as [Strings]",
              target(&fs, "w2k", "x86") == 0 && strstr(inf(&fs), expect) &&
              !strstr(inf(&fs), cases[i].dropped) && !strstr(inf(&fs), "[Strings.") &&
              strstr(report(&fs), "W17 language strings written as [Strings]: Strings."));
        sprintf(expect, "/out/%s", cases[i].kept);
        CHECK("W17 the kept language evaluates the INF", find(&fs, expect) != NULL);
        clear(&fs);
    }
}

static int has16(Fs *fs, const char *path, const char *ascii)
{
    Item *f = find(fs, path);
    unsigned char want[256];
    size_t n = strlen(ascii), i;
    if (!f || 2 * n > sizeof(want))
        return 0;
    for (i = 0; i < n; ++i) {
        unsigned c = (unsigned char)ascii[i];
        unsigned u = c == 1 ? 0xae : c;
        want[2 * i] = (unsigned char)u;
        want[2 * i + 1] = (unsigned char)(u >> 8);
    }
    for (i = 0; i + 2 * n <= f->size; ++i)
        if (!memcmp(f->data + i, want, 2 * n))
            return 1;
    return 0;
}

static void unicode_mode(void)
{
    static const char *const refused[] = {"nt31", "nt4", "w95", "w98", "w98se", "me"};
    const char *args[] = {"infconvc", "/in", "/os", "w2k", "/out", "/out", "/unicode"};
    const char *source = BASIC "[Strings]" N "Reg = \"Maker\xc2\xae\"" N
                         "[Strings.0407]" N "Reg = German" N;
    size_t i;
    Fs fs;
    setup(&fs);
    encoded(&fs, "/in/dev.inf", U8_BOM, source);
    CHECK("W17 /unicode on 2000", run(&fs, NULL, NULL, COUNT(args), args) == 0);
    CHECK("W17 /unicode writes UTF-16LE with its mark",
          !memcmp(text(&fs, "/out/dev.inf"), "\xff\xfe;\0", 4) &&
          has16(&fs, "/out/dev.inf", "Reg = \"Maker\1\"\r\n") &&
          has16(&fs, "/out/dev.inf", "[Strings.0407]\r\nReg = German\r\n") &&
          strstr(report(&fs), "W17 Unicode text kept") && !strstr(report(&fs), "U+00AE"));
    clear(&fs);
    for (i = 0; i < COUNT(refused); ++i) {
        setup(&fs);
        encoded(&fs, "/in/dev.inf", U8_BOM, source);
        args[3] = refused[i];
        CHECK("W17 /unicode refused before 2000", run(&fs, NULL, NULL, COUNT(args), args) == 2 &&
              !find(&fs, "/out") && strstr(fs.console, "/unicode is for Windows 2000 and later"));
        clear(&fs);
    }
}

static void exclude_from_select(void)
{
    static const char head[] =
        "[Version]" N "Signature=\"$CHICAGO$\"" N "[Manufacturer]" N "V=M,NTx86" N
        "[M.NTx86]" N "Hidden = A,USB\\HIDDEN" N "Visible = A,USB\\VISIBLE" N
        "[A]" N "AddReg = R" N "[ControlFlags]" N;
    static const char tail[] =
        "[R]" N "HKR,,X,,1" N "[USB\\HIDDEN]" N "Unrelated = 1" N;
    static const struct {
        const char *input, *nine, *nt;
        size_t removed;
    } cases[] = {
        {"ExcludeFromSelect = *" N, "", "ExcludeFromSelect = *" N, 1},
        {"ExcludeFromSelect = USB\\HIDDEN" N "CopyFilesOnly = USB\\VISIBLE,USB\\UNLISTED" N,
         "CopyFilesOnly = USB\\VISIBLE" N,
         "ExcludeFromSelect = USB\\HIDDEN" N "CopyFilesOnly = USB\\VISIBLE" N, 1},
        {"eXcLuDeFrOmSeLeCt = USB\\HIDDEN,\\" N "    USB\\UNLISTED ; continued" N
         "ExcludeFromSelect = USB\\VISIBLE" N "ExcludeFromSelect = USB\\UNLISTED" N,
         "",
         "eXcLuDeFrOmSeLeCt = USB\\HIDDEN" N "ExcludeFromSelect = USB\\VISIBLE" N, 3},
        {"ExcludeFromSelect = USB\\HIDDEN,USB\\UNLISTED,*" N, "",
         "ExcludeFromSelect = USB\\HIDDEN,*" N, 1}
    };
    static const char reason[] = "keep converted models selectable on 9x";
    Fs fs;
    size_t i, j;
    char input[512], want[256];
    for (i = 0; i < COUNT(cases); ++i) {
        sprintf(input, "%s%s%s", head, cases[i].input, tail);
        for (j = 0; j < InfConvTargetCount; ++j) {
            const InfConvTarget *os = &InfConvTargets[j];
            const char *log;
            setup(&fs);
            string_file(&fs, "/in/dev.inf", input);
            CHECK("S8 converts", target(&fs, os->id, "x86") == 0);
            sprintf(want, "[ControlFlags]" N "%s" N "[R]" N "HKR,,X,,1" N,
                    os->nt ? cases[i].nt : cases[i].nine);
            CHECK("S8 exact ControlFlags and following section", strstr(inf(&fs), want));
            CHECK("S8 retains both models without following hardware IDs as section names",
                  strstr(inf(&fs), "Hidden = A,USB\\HIDDEN" N) &&
                  strstr(inf(&fs), "Visible = A,USB\\VISIBLE" N) &&
                  !strstr(inf(&fs), "[USB\\HIDDEN]"));
            log = text(&fs, "/out/INFCONV.LOG");
            CHECK("S8 one report and log entry per 9x exclusion",
                  occurrences(report(&fs), reason) == (os->nt ? 0 : cases[i].removed) &&
                  occurrences(log, reason) == (os->nt ? 0 : cases[i].removed));
            if (!os->nt)
                CHECK("S8 logs the first physical line of the exclusion",
                      strstr(log, "rule: S8 dev.inf [ControlFlags] line 11: "));
            clear(&fs);
        }
    }
}

static void selection(void)
{
    const char input[] =
        "[Version]" N "Signature=\"$CHICAGO$\"" N "[Manufacturer]" N
        "Vendor=Models,NTx86.5.1,NTx86.6.0,NTx86.6.1,NTamd64.6.1" N
        "[Models]" N "[Models.NTx86.5.1]" N "Not a model" N "[Models.NTx86.6.0]" N
        "[Models.NTx86.6.1]" N "Good = A,USB\\OK" N "Broken = Missing,USB\\DROP" N
        "[Models.NTamd64.6.1]" N "Wide = B,USB\\WIDE" N
        "[A.NT]" N "AddReg = Data" N "[A.NT.HW]" N "Needs = Hardware" N
        "[A.NT.LogConfig]" N "Some = Other" N "[Hardware]" N "Text = 10" N
        "[Other]" N "Text = 22" N "[A.NTamd64]" N
        "[Data]" N "HKR,,X,,1" N "[B.NTamd64]" N "Text = wide" N
        "[ControlFlags]" N "ExcludeFromSelect = USB\\OK,USB\\DROP,USB\\WIDE" N
        "[Unrelated]" N "No = 1" N;
    const char *const systems[] = {"w2k", "xp", "nt4", "w98se"};
    Fs fs;
    size_t i;
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        CHECK("S3 conversion fallback", target(&fs, systems[i], "x86") == 0);
        CHECK("S3 lowest nonempty decorated section",
              strstr(report(&fs), "S3 fallback section: Models.NTx86.6.1" N));
        CHECK("S5 target form", strstr(inf(&fs), "Vendor = Models" N) &&
              strstr(inf(&fs), "[Models]" N) && !strstr(inf(&fs), "Models.NTx86"));
        CHECK("S6 platform and missing install",
              strstr(inf(&fs), i == 3 ? "[A]" N : "[A.NT]" N) &&
              !strstr(inf(&fs), "USB\\DROP") && strstr(report(&fs), "S6 [Models.NTx86.6.1] Broken"));
        CHECK("S7 sibling", strstr(inf(&fs), i == 3 ? "[A.LogConfig]" N : "[A.NT.LogConfig]" N));
        CHECK("S8 closure and ControlFlags", strstr(inf(&fs), "[Data]" N) &&
              strstr(inf(&fs), "[Other]" N) && !strstr(inf(&fs), "[Unrelated]") &&
              !strstr(inf(&fs), "NTamd64") &&
              (i == 3 ? !strstr(inf(&fs), "ExcludeFromSelect") &&
                        strstr(report(&fs), "keep converted models selectable on 9x") != NULL
                      : strstr(inf(&fs), "ExcludeFromSelect = USB\\OK" N) != NULL));
        clear(&fs);
    }
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    CHECK("S2 on Windows 7", target(&fs, "w7", "x86") == 0 &&
          !strstr(report(&fs), "S3 fallback section") && strstr(inf(&fs), "USB\\OK"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    CHECK("S4/S5 architecture", target(&fs, "xp", "x64") == 0 &&
          strstr(inf(&fs), "Vendor = Models,NTamd64" N) &&
          strstr(inf(&fs), "[Models.NTamd64]" N "Wide = B,USB\\WIDE" N) &&
          !strstr(inf(&fs), "USB\\OK"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC);
    CHECK("S4 empty package", target(&fs, "xp", "x64") == 2 && !find(&fs, "/out"));
    clear(&fs);

    setup(&fs);
    fs.system = "w10";
    fs.build = 19045;
    string_file(&fs, "/in/dev.inf",
        "[Manufacturer]" N "V=M,NTx86.10.0.3,NT.10.0,NTx86.10.0.1.0x10.19000,NTx86.10.0...22000" N
        "[M.NTx86.10.0.3]" N "Server=A,SERVER" N "[M.NT.10.0]" N "Generic=A,GENERIC" N
        "[M.NTx86.10.0.1.0x10.19000]" N "Desktop=A,DESKTOP" N
        "[M.NTx86.10.0...22000]" N "Future=A,FUTURE" N "[A]" N);
    CHECK("S1 product, suite and running build", target(&fs, "w10", "x86") == 0 &&
          strstr(inf(&fs), "DESKTOP") && !strstr(inf(&fs), "FUTURE") &&
          strstr(report(&fs), "suite mask assumed applicable"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Manufacturer]" N "V = M,NTx86.5.0,NTx86.5.1" N
        "[M.NTx86.5.0]" N "Older=I,HW" N
        "[I.Win]" N "Tag=9x" N "[I.NTx86]" N "Tag=NT" N);
    CHECK("S3 highest Windows match may be absent", target(&fs, "xp", "x86") == 0 &&
          strstr(report(&fs), "S3 fallback section: M.NTx86.5.0") &&
          !strstr(inf(&fs), "Tag=9x"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "Tag=base" N
        "[Install.Win]" N "Tag=9x" N "[Install.NT]" N "Tag=NT" N);
    CHECK("S6 Win decoration precedes base and NT on 9x",
          target(&fs, "w98se", "x86") == 0 && strstr(inf(&fs), "[Install.Win]") &&
          !strstr(inf(&fs), "Tag=base") && !strstr(inf(&fs), "Tag=NT"));
    clear(&fs);
}

static void exact_rewrite(void)
{
    const char input[] =
        "[Version]" N "Signature=\"$CHICAGO$\"" N "PnpLockdown=1" N
        "[Manufacturer]" N "Vendor = Models" N
        "[Models]" N "Device = Install,HW" N
        "[Install]" N "*IfType=6" N "Include=machine.inf" N "Needs=PciASPMOptOut" N
        "[DestinationDirs]" N "DefaultDestDir=13" N;
    const char expected[] = HEADER
        N "[Version]" N "Signature = \"$Windows NT$\"" N
        N "[Manufacturer]" N "Vendor = Models" N
        N "[Models]" N "Device = Install,HW" N
        N "[Install]" N
        N "[DestinationDirs]" N "DefaultDestDir = 12" N;
    const char expected_report[] =
        "RDC INF Converter conversion report" N "Target: xp" N "Architecture: x86" N
        "This target warns about the unsigned package and installs if accepted." N
        "I7 Names looked up at run time are not checked." N
        "INF: dev.inf" N "S2/S3 models: Models" N
        "W11 [Install] *IfType=6 -> dropped | target setup route" N
        "W7 [Install] Include=machine.inf -> dropped | system INF sections on target" N
        "W7 [Install] Needs=PciASPMOptOut -> dropped | system INF sections on target" N
        "W2 [Version] Signature=\"$CHICAGO$\" -> Signature = \"$Windows NT$\" | NT INF signature" N
        "W3 [Version] PnpLockdown=1 -> dropped | requires Vista" N
        "W5 [DestinationDirs] DefaultDestDir=13 -> DefaultDestDir = 12"
        " | driver store directory becomes drivers directory" N
        "Model lines: 1" N;
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    CHECK("W2/W3/W5/W7/W11 rewrite returns success", target(&fs, "xp", "x86") == 0);
    same(&fs, "/out/dev.inf", expected, sizeof(expected) - 1, "rewrite exact INF");
    same(&fs, "/out/INFCONV.TXT", expected_report, sizeof(expected_report) - 1, "rewrite exact report");
    clear(&fs);
}


static void rewriting(void)
{
    Fs fs;
    const char input[] =
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N
        "ClassGuid={4D36E972-E325-11CE-BFC1-08002BE10318}" N
        "PnpLockdown=1" N "DriverVer=%FixtureVersion%" N
        "DriverPackageType=PlugAndPlay" N "CatalogFile=good.cat" N
        "CatalogFile.NTamd64=wrong.cat" N
        "[Manufacturer]" N "V=M" N "[M]" N "Desc=I,USB\\YES" N
        "[I.NT]" N "Characteristics=0x84" N "BusType=15" N
        "*IfType=6" N "*MediaType=0" N "*PhysicalMediaType=14" N
        "CopyFiles=@driver.dat" N "AddReg=Reg" N
        "AddProperty=Prop" N "DelProperty=Prop" N "FeatureScore=F0" N
        "AddComponent=Component" N "AddSoftware=Software" N "AddEventProvider=Event" N
        "Include=machine.inf,ks.inf,wdmaudio.inf" N
        "Needs=PciASPMOptOut,KS.Registration,WDMAUDIO.Registration.NT" N
        "[I.NT.Services]" N "AddService=DeviceSvc,2,Service,EventLog" N
        "[Service]" N "ServiceBinary=%13%\\driver.sys" N
        "[EventLog]" N "AddReg=EventReg" N "[EventReg]" N "HKR,,Value,,1" N
        "[I.NT.HW]" N "AddReg=HWReg" N "[HWReg]" N "HKR,,HW,,1" N
        "[I.NT.CoInstallers]" N "CopyFiles=CoFiles" N "AddReg=CoReg" N
        "[I.NT.Wdf]" N "KmdfService=DeviceSvc,KMDF" N
        "[I.NT.Interfaces]" N "AddInterface={GUID},,Iface" N "[Iface]" N "AddReg=Reg" N
        "[I.NT.Components]" N "AddComponent=Component" N
        "[I.NT.Software]" N "AddSoftware=Software" N "[I.NT.Filters]" N "AddFilter=Filter" N
        "[KMDF]" N "KmdfLibraryVersion=1.13" N
        "[CoFiles]" N "WdfCoInstaller01011.dll" N "Extra.dat" N
        "[CoReg]" N "HKR,,CoInstallers32,0x10000,\"WdfCoInstaller01011.dll,WdfCoInstaller\"" N
        "[DestinationDirs]" N "DefaultDestDir=13" N
        "[Reg]" N "HKR,,Dword,0x00010003,0x12345678" N
        "HKR,,Expand,0x00020000,\"%13%\\file\"" N
        "HKR,,Multi,0x00010000,a,b" N "HKR,,*SpeedDuplex,,1" N
        "HKR,Ndi\\params\\JumboPacket,ParamDesc,,Jumbo" N
        "HKR,Ndi\\Interfaces,LowerRange,0,ethernet" N
        "HKR,Ndi,DeviceID,0,Vendor" N
        "HKR,Ndi,Service,0,DeviceSvc" N
        "HKLM,Ndi,Service,0,Absolute" N;
    const char *const systems[] = {"nt4", "w95", "w98se", "w2k", "xp", "ws03", "vista", "w7"};
    size_t i;
    for (i = 0; i < COUNT(systems); ++i) {
        const char *s = systems[i];
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        string_file(&fs, "/in/good.cat", "catalog");
        string_file(&fs, "/in/wrong.cat", "wrong");
        string_file(&fs, "/in/driver.dat", "driver");
        string_file(&fs, "/in/WdfCoInstaller01011.dll", "framework");
        string_file(&fs, "/in/Extra.dat", "extra");
        CHECK("W conversion writes", target(&fs, s, "x86") != 2);
        CHECK("W4 DriverVer kept", strstr(inf(&fs), "DriverVer=%FixtureVersion%"));
        CHECK("W5 directory mapping", strstr(inf(&fs), "%12%\\file") && !strstr(inf(&fs), "%13%"));
        CHECK("W12 keywords and params retained", strstr(inf(&fs), "*SpeedDuplex") &&
              strstr(inf(&fs), "Ndi\\params\\JumboPacket"));
        CHECK("W18 catalog kept and reported", find(&fs, "/out/good.cat") &&
              !find(&fs, "/out/wrong.cat") && strstr(report(&fs), "catalog no longer matches"));
        CHECK("W13 recent directives dropped", !strstr(inf(&fs), "FeatureScore=") &&
              !strstr(inf(&fs), "[I.NT.Components]") && !strstr(inf(&fs), "[I.NT.Software]") &&
              !strstr(inf(&fs), "AddEventProvider=") && !strstr(inf(&fs), "[I.NT.Filters]"));
        if (i < 6) {
            CHECK("W3 lockdown and W11 NDIS metadata dropped",
                  !strstr(inf(&fs), "PnpLockdown") && !strstr(inf(&fs), "*IfType") &&
                  !strstr(inf(&fs), "*PhysicalMediaType") && !strstr(inf(&fs), "AddProperty"));
            CHECK("W14 KMDF omissions", !strstr(inf(&fs), "KmdfService") &&
                  !find(&fs, "/out/WdfCoInstaller01011.dll") &&
                  strstr(report(&fs), "P6 skipped: WdfCoInstaller01011.dll"));
            CHECK("W7 Needs/Include paired rewrite",
                  !strstr(inf(&fs), "machine.inf") && !strstr(inf(&fs), "PciASPMOptOut") &&
                  strstr(inf(&fs), "KS.Registration"));
        } else {
            CHECK("W14 native KMDF kept", strstr(inf(&fs), "KmdfService") &&
                  find(&fs, "/out/WdfCoInstaller01011.dll"));
            CHECK("W7 Vista/W7 ASPM kept", strstr(inf(&fs), "Needs=PciASPMOptOut") &&
                  (i != 6 || strstr(report(&fs), "Vista availability unverified")));
        }
        if (i == 1 || i == 2) {
            CHECK("W1/W8 legacy signature and directive filtering",
                  strstr(inf(&fs), "\"$CHICAGO$\"") && !strstr(inf(&fs), "BusType=") &&
                  !strstr(inf(&fs), "[I.Services]") && !strstr(inf(&fs), "[I.HW]") &&
                  !strstr(inf(&fs), "[I.Interfaces]") && !strstr(inf(&fs), "[I.CoInstallers]"));
            CHECK("W6 legacy destination", strstr(inf(&fs), i == 1 ?
                  "DefaultDestDir = 10,system32\\drivers" N : "DefaultDestDir = 11" N));
            CHECK("W10 DWORD, expandable and multi-string",
                  strstr(inf(&fs), "HKR,,Dword,0x00000003,78,56,34,12" N) &&
                  strstr(inf(&fs), "HKR,,Expand,0x00000000,\"%12%\\file\"") &&
                  strstr(inf(&fs), "HKR,,Multi,0x00010000,a,b") && strstr(report(&fs), "multi-string retained"));
            if (i == 1) {
                CHECK("W9a Win95 node and class", strstr(inf(&fs), "Class = System") &&
                      strstr(inf(&fs), "4D36E97D") && strstr(inf(&fs), "DevLoader,,*WDMKIT") &&
                      strstr(inf(&fs), "NTMPDriver,,driver.sys") && !strstr(inf(&fs), "Ndi\\Interfaces"));
                CHECK("W9a Win95 keeps the miniport's Ndi Service", strstr(inf(&fs), "HKR,Ndi,Service,0,DeviceSvc") &&
                      !strstr(inf(&fs), "HKLM,Ndi,Service") && !strstr(inf(&fs), "HKR,Ndi,DeviceID,0,Vendor"));
            } else {
                CHECK("W9 W98SE Ethernet loader", strstr(inf(&fs), "DevLoader,,*ndis") &&
                      strstr(inf(&fs), "DeviceVxDs,,driver.sys") && strstr(inf(&fs), "LogDriverName,,DeviceSvc") && strstr(inf(&fs), "HKR,Ndi,DeviceID,,\"USB\\YES\"") &&
                      strstr(inf(&fs), "UpperRange,,\"ndis3,ndis4,ndis5\"") &&
                      strstr(inf(&fs), "Ndi\\Install,ndis5,,") &&
                      strstr(inf(&fs), dp_name("I", ".INFCONV.Ndi")) &&
                      strstr(inf(&fs), "WDMAUDIO.Registration" N));
            }
        } else {
            CHECK("S7 installed service and event closure", strstr(inf(&fs), "[EventLog]") &&
                  strstr(inf(&fs), "[EventReg]"));
        }
        if (i == 0)
            CHECK("W14/W16 host commands", strstr(report(&fs), "HOSTCTL kmdf register") &&
                  strstr(report(&fs), "HOSTCTL install DeviceSvc driver.sys /inf dev.inf"));
        if (i == 4 || i == 5)
            CHECK("W14 unsupported KMDF version", strstr(report(&fs), "KMDF version above 1.11: 1.13"));
        clear(&fs);
    }

    /* W16: the HOSTCTL steps are given once per INF, however many install
     * sections name the same service and image. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", "[Version]" N "Signature = \"$Windows NT$\"" N "Class = Net" N
        "[Manufacturer]" N "Vendor = Models" N "[Models]" N "A = One,USB\\VID_0001" N "B = Two,USB\\VID_0002" N
        "[One.NT]" N "[One.NT.Services]" N "AddService = Svc,2,SvcInst" N
        "[Two.NT]" N "[Two.NT.Services]" N "AddService = Svc,2,SvcInst" N
        "[SvcInst]" N "ServiceType=1" N "StartType=3" N "ErrorControl=1" N "ServiceBinary=%12%\\svc.sys" N);
    target(&fs, "nt4", "x86");
    CHECK("W16 steps once per INF", occurrences(report(&fs), "W16 HOSTCTL install Svc svc.sys /inf dev.inf") == 1 &&
          occurrences(report(&fs), "W16 NDIS: install the WinWDM NDIS component.") == 1);
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "Include=vendor-system.inf" N "Needs=NeverKnown" N
        "[Install.Wdf]" N "UmdfService=Fixture,UMDF" N
        "[UMDF]" N "UmdfLibraryVersion=1.9" N);
    CHECK("W7 unknown and W15 UMDF conversion", target(&fs, "xp", "x86") == 3);
    CHECK("W7 unknown pair kept", strstr(inf(&fs), "Include=vendor-system.inf") &&
          strstr(inf(&fs), "Needs=NeverKnown") && strstr(report(&fs), "W7 Needs not known"));
    CHECK("W15 UMDF kept and reported", strstr(inf(&fs), "UmdfService=Fixture,UMDF") &&
          strstr(inf(&fs), "UmdfLibraryVersion=1.9") && strstr(report(&fs), "W15 UMDF not served"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC
        "[Install.Services]" N "AddService=Wdm,2,Wdm.Service" N
        "[Wdm.Service]" N "ServiceBinary=%12%\\wdm.sys" N);
    CHECK("W9 WDM on 98 and Me", target(&fs, "me", "x86") == 0 &&
          strstr(inf(&fs), "DevLoader,,*ntkern") &&
          strstr(inf(&fs), "NTMPDriver,,wdm.sys"));
    clear(&fs);
}

static void added_rules(void)
{
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC
        "[Install.Wdf]" N "UmdfService=Fixture,UMDF" N "[UMDF]" N "UmdfLibraryVersion=1.9" N);
    CHECK("W8 a 9x INF has no .Wdf, UMDF or not", target(&fs, "w98se", "x86") == 0 &&
          !strstr(inf(&fs), "Wdf") && !strstr(inf(&fs), "Umdf") &&
          strstr(report(&fs), "W8 [Install.Wdf] UmdfService=Fixture,UMDF -> dropped"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Manufacturer]" N "V = M,NT,NTx86.6.1" N "[M.NT]" N "Generic = I,HW" N
        "[M.NTx86.6.1]" N "Newer = I,NEW" N "[I.NTamd64]" N);
    CHECK("S2 a plain NT decoration is the x64 Windows match", target(&fs, "xp", "x64") == 0 &&
          strstr(inf(&fs), "V = M,NTamd64" N) &&
          strstr(inf(&fs), "[M.NTamd64]" N "Generic = I,HW" N) &&
          strstr(text(&fs, "/out/INFCONV.LOG"), "Windows match M.NT; used M.NT; S2"));
    clear(&fs);
}

static void firmware_alias(void)
{
    static const char *const systems[] = {"w98se", "me", "w98", "w95", "w2k"};
    static const char vendor[] =
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N
        "[Manufacturer]" N "Vendor=Models" N "[Models]" N "Device=Install,USB\\VID_0001" N
        "[Install.NT]" N "CopyFiles=NT.CopyFiles" N
        "[DestinationDirs]" N "NT.CopyFiles = 12" N
        "[SourceDisksFiles]" N "Patch_7662.bin=1" N "FW_7662.bin=1" N
        "[SourceDisksNames]" N "1=Disk" N
        "[NT.CopyFiles]" N "Patch_7662.bin,,,2" N "FW_7662.bin,,,2" N;
    static const char alias[] = "PAT7662.BIN,Patch_7662.bin";
    const char *firmware_row = strstr(vendor, "FW_7662.bin,,,2" N);
    char existing[sizeof(vendor) + sizeof(alias) + sizeof(N)];
    Fs fs;
    size_t i;

    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", vendor);
        string_file(&fs, "/in/Patch_7662.bin", "patch");
        string_file(&fs, "/in/FW_7662.bin", "firmware");
        CHECK("firmware package converts", target(&fs, systems[i], "x86") == 0);
        if (i < 2) {
            CHECK("firmware retains all three system copies",
                  strstr(inf(&fs), "[NT.CopyFiles]" N
                         "PATCH_76.BIN,,,2" N "PAT7662.BIN,PATCH_76.BIN" N "FW_7662.bin,,,2" N) &&
                  strstr(inf(&fs), "[DestinationDirs]" N "NT.CopyFiles = 11" N));
            CHECK("only the original filenames are needed on the source disk",
                  find(&fs, "/out/PATCH_76.BIN") && find(&fs, "/out/FW_7662.bin") &&
                  !find(&fs, "/out/PAT7662.BIN") && occurrences(inf(&fs), "PAT7662.BIN") == 1);
            CHECK("W24 reported", strstr(report(&fs), "W24"));
        } else {
            CHECK("firmware alias is limited to 98 SE and Me", !strstr(inf(&fs), "PAT7662.BIN"));
        }
        clear(&fs);
    }

    sprintf(existing, "%.*s%s" N "%s", (int)(firmware_row - vendor),
            vendor, alias, firmware_row);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", existing);
    string_file(&fs, "/in/Patch_7662.bin", "patch");
    string_file(&fs, "/in/FW_7662.bin", "firmware");
    CHECK("firmware package with an alias converts", target(&fs, "w98se", "x86") == 0);
    CHECK("existing firmware alias is kept once after the patch row",
          strstr(inf(&fs), N "PATCH_76.BIN,,,2" N "PAT7662.BIN,PATCH_76.BIN" N) &&
          occurrences(inf(&fs), "PAT7662.BIN,") == 1);
    clear(&fs);
}

static void package_disk_paths(void)
{
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC
        "CopyFiles=@root.dat,@unc.dat,@parent.dat,@drive.dat" N
        "[SourceDisksNames]" N "1=Disk,,,\\i386" N "2=UNC,,,\\\\server\\share" N
        "3=Parent,,,\\..\\x" N "4=Drive,,,C:\\i386" N
        "[SourceDisksFiles]" N "root.dat=1" N "unc.dat=2" N "parent.dat=3" N "drive.dat=4" N);
    item(&fs, "/in/i386", NULL, 0);
    string_file(&fs, "/in/i386/root.dat", "data");
    CHECK("P3 package warns about refused disk paths", target(&fs, "w7", "x86") == 3);
    same(&fs, "/out/i386/root.dat", "data", 4, "P3 disk-root path and bytes");
    CHECK("P3 preserves the disk-root field", strstr(inf(&fs), "1=Disk,,,\\i386"));
    CHECK("P3 refuses a UNC disk path", strstr(report(&fs), "P3 refused source path: unc.dat"));
    CHECK("P3 refuses traversal from the disk root",
          strstr(report(&fs), "P3 refused source path: parent.dat"));
    CHECK("P3 refuses a drive in the disk path", strstr(report(&fs), "P3 refused source path: drive.dat"));
    clear(&fs);
}

static void package(void)
{
    Fs fs;
    const char input[] = BASIC
        "CopyFiles=Files,@TagData.dat,@Missing.dat,@Bad.dat,@cabsys.sys" N
        "CopyINF=comp.inf" N
        "[Files]" N "Installed.dat,Original.dat,,0x10" N
        "[SourceDisksNames]" N "1=\"Disk\",,,wrong" N "2=\"Cab\",m.cab,,cab" N
        "[SourceDisksNames.x86]" N "1=\"Disk\",marker.tag,,disk" N
        "[SourceDisksFiles]" N "Original.dat=1,wrong" N "Bad.dat=1,..\\outside" N "cabsys.sys=2" N
        "[SourceDisksFiles.x86]" N "Original.dat=1,sub" N "TagData.dat=1" N
        "[SourceDisksFiles.amd64]" N "Original.dat=1,otherarch" N;
    const char *args[] = {"infconvc", "/in", "/os", "w7", "/inf", "DEV.inf",
          "/out", "/out", "/report", "/duplicate.txt"};
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    string_file(&fs, "/in/comp.inf", "standalone byte stream");
    string_file(&fs, "/in/skip.inf", BASIC);
    item(&fs, "/in/disk", NULL, 0);
    item(&fs, "/in/disk/sub", NULL, 0);
    item(&fs, "/in/cab", NULL, 0);
    string_file(&fs, "/in/disk/sub/Original.da_", "compressed");
    string_file(&fs, "/in/disk/TagData.dat", "file");
    string_file(&fs, "/in/disk/marker.tag", "tag");
    string_file(&fs, "/in/cab/m.cab", "cabinet");
    string_file(&fs, "/in/disk/sub/unreferenced", "unused");
    CHECK("P5 package warning", run(&fs, NULL, NULL, COUNT(args), args) == 3);
    CHECK("P1 source side of rename", strstr(inf(&fs), "Installed.dat,Original.dat,,0x10") &&
          !find(&fs, "/out/disk/sub/Installed.dat"));
    CHECK("P2 arch sources", find(&fs, "/out/disk/TagData.dat") &&
          !strstr(inf(&fs), "SourceDisksFiles.amd64"));
    same(&fs, "/out/disk/sub/Original.da_", "compressed", 10, "P3 compressed path and bytes");
    CHECK("P3 disk fields and tag", find(&fs, "/out/disk/marker.tag") &&
          strstr(inf(&fs), "1=\"Disk\",marker.tag,,disk"));
    CHECK("P3 reject traversal", strstr(report(&fs), "P3 refused source path: Bad.dat"));
    CHECK("P3 cabinet stays intact", find(&fs, "/out/cab/m.cab") &&
          strstr(report(&fs), "cabinet images not checked") && !find(&fs, "/out/cab/cabsys.sys"));
    same(&fs, "/out/comp.inf", "standalone byte stream", 22, "P3 CopyINF unchanged");
    CHECK("P5 missing warned", strstr(report(&fs), "P5 missing file: Missing.dat"));
    CHECK("P6 recursive skipped file",
          strstr(report(&fs), "P6 skipped: disk/sub/unreferenced") && !find(&fs, "/out/disk/sub/unreferenced"));
    CHECK("P9 selects one INF", !find(&fs, "/out/skip.inf") && strstr(report(&fs), "P6 skipped: skip.inf"));
    same(&fs, "/duplicate.txt", report(&fs), strlen(report(&fs)), "P10 report copy exact");
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@one.dat" N);
    string_file(&fs, "/in/dev2.inf", BASIC "CopyFiles=@one.dat" N);
    string_file(&fs, "/in/one.dat", "data");
    CHECK("P9 all INFs plus one shared file", target(&fs, "xp", "x86") == 0 &&
          find(&fs, "/out/dev.inf") && find(&fs, "/out/dev2.inf") && find(&fs, "/out/one.dat"));
    clear(&fs);
}

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char *p, unsigned long v)
{
    put16(p, (unsigned)v);
    put16(p + 2, (unsigned)(v >> 16));
}

static void image(unsigned char *b, int x64, const char *module,
                  const char *const *names, size_t n, int provide)
{
    unsigned char *opt = b + 0x98;
    unsigned char *dir = opt + (x64 ? 112 : 96);
    unsigned char *sect = opt + (x64 ? 240 : 224);
    size_t i, pos = 0x380, width = x64 ? 8 : 4;
    memset(b, 0, 1536);
    memcpy(b, "MZ", 2);
    put32(b + 0x3c, 0x80);
    memcpy(b + 0x80, "PE\0\0", 4);
    put16(b + 0x84, x64 ? 0x8664 : 0x14c);
    put16(b + 0x86, 1);
    put16(b + 0x94, x64 ? 240 : 224);
    put16(opt, x64 ? 0x20b : 0x10b);
    put32(opt + 60, 0x200);
    put32(dir - 4, 16);
    put32(sect + 12, 0x1000);
    put32(sect + 16, 0x400);
    put32(sect + 20, 0x200);
    if (module) {
        put32(dir + 8, 0x1000);
        put32(dir + 12, 40);
        put32(b + 0x200 + 12, 0x1050);
        put32(b + 0x200 + 16, 0x1080);
        strcpy((char *)b + 0x250, module);
        for (i = 0; i < n; ++i) {
            unsigned char *thunk = b + 0x280 + width * i;
            if (*names[i] == '#') {
                put32(thunk, strtoul(names[i] + 1, NULL, 10) | (x64 ? 0 : 0x80000000UL));
                if (x64)
                    put32(thunk + 4, 0x80000000UL);
            } else {
                put32(thunk, (unsigned long)(pos - 0x200 + 0x1000));
                strcpy((char *)b + pos + 2, names[i]);
                pos += strlen(names[i]) + 3;
            }
        }
    }
    if (provide) {
        put32(dir, 0x1100);
        put32(dir + 4, 64);
        put32(b + 0x300 + 16, 17);
        put32(b + 0x300 + 20, 1);
        put32(b + 0x300 + 24, 1);
        put32(b + 0x300 + 28, 0x1140);
        put32(b + 0x300 + 32, 0x1144);
        put32(b + 0x300 + 36, 0x1148);
        put32(b + 0x340, 0x1190);
        put32(b + 0x344, 0x1150);
        strcpy((char *)b + 0x350, "Actual");
    }
}

static int raw_import_visit(void *context, const char *module, const char *name,
                            unsigned ordinal, unsigned long iat)
{
    unsigned *seen = context;
    CHECK("raw import visitor reports the module basename", !strcmp(module, "other.sys"));
    if ((*seen)++ == 0) {
        CHECK("raw import visitor reports a named import and its IAT slot",
              name && !strcmp(name, "NdisMRegisterMiniportDriver") && !ordinal && iat == 0x1080);
        return 1;
    }
    CHECK("raw import visitor reports a non-NDIS ordinal and its IAT slot",
          !name && ordinal == 23 && iat == 0x1084);
    return 0;
}

static void raw_ndis_imports(void)
{
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    static const char *const legacy[] = {"NdisMRegisterMiniport"};
    static const char *const mixed[] = {"NdisMRegisterMiniportDriver", "NdisMRegisterMiniport"};
    static const char *const ordinal[] = {"NdisMRegisterMiniportDriver", "#23"};
    static const char *const lower[] = {"ndisMRegisterMiniportDriver"};
    unsigned seen = 0;
    unsigned char b[1536];
    unsigned char *delay = b + 0x98 + 96 + 13 * 8;

    image(b, 0, "path\\NDIS.SYS", modern, COUNT(modern), 0);
    CHECK("raw NDIS 6 classifier accepts a case-insensitive module basename and IAT fallback",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_NDIS6);
    put32(b + 0x200, 0x1090);
    memcpy(b + 0x290, b + 0x280, 8);
    put32(b + 0x280, 1);
    CHECK("raw NDIS 6 classifier prefers the original import lookup table",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_NDIS6);
    put32(delay, 0x1100);
    put32(delay + 4, 64);
    CHECK("raw NDIS 6 classifier accepts an empty delay import table",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_NDIS6);
    b[0x320] = 1;
    CHECK("raw NDIS 6 classifier refuses nonempty delay imports",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_DELAY);
    CHECK("raw NDIS 6 classifier refuses a truncated raw section",
          Wk6ClassifyRawImports(b, sizeof(b) - 1, NULL, NULL) == WK6_IMPORT_MALFORMED);
    image(b, 0, "ndis.sys", legacy, COUNT(legacy), 0);
    CHECK("raw NDIS 6 classifier distinguishes legacy registration",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_LEGACY);
    image(b, 0, "ndis.sys", mixed, COUNT(mixed), 0);
    CHECK("raw NDIS 6 classifier refuses mixed registration",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_MIXED);
    image(b, 0, "ndis.sys", ordinal, COUNT(ordinal), 0);
    CHECK("raw NDIS 6 classifier refuses NDIS ordinals",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_NDIS_ORDINAL);
    image(b, 0, "ndis.sys", lower, COUNT(lower), 0);
    CHECK("raw NDIS 6 classifier matches the import name case-sensitively",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_OTHER);
    image(b, 0, "other.sys", modern, COUNT(modern), 0);
    CHECK("raw NDIS 6 classifier ignores registration imports from other providers",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_OTHER);
    image(b, 0, "path/other.sys", ordinal, COUNT(ordinal), 0);
    CHECK("raw NDIS 6 classifier can report route-specific visitor refusal",
          Wk6ClassifyRawImports(b, sizeof(b), raw_import_visit, &seen) ==
          WK6_IMPORT_VISITOR_REFUSED && seen == 2);
    image(b, 1, "ndis.sys", modern, COUNT(modern), 0);
    CHECK("raw NDIS 6 classifier refuses PE32+",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_WRONG_ARCH);
    image(b, 0, "ndis.sys", modern, COUNT(modern), 0);
    put32(b + 0x98 + 96 + 12, 20);
    CHECK("raw NDIS 6 classifier requires an import descriptor terminator",
          Wk6ClassifyRawImports(b, sizeof(b), NULL, NULL) == WK6_IMPORT_MALFORMED);
}

static void imports(void)
{
    const InfConvModule modules[] = {{"test.sys", 1U << 10}};
    const InfConvName names[] = {
        {0, "Default", "----------W"}, {0, "Native", "----------N"},
        {0, "Option", "----------O"}
    };
    const InfConvCatalog catalog = {modules, COUNT(modules), names, COUNT(names)};
    const char *args[] = {"infconvc", "/in", "/out", "/out", "/quiet"};
    const char *const uses[] = {"Native", "Default", "Option", "Missing", "#17"};
    const char *const pkg[] = {"Actual", "#17"};
    const char *const mdl[] = {"IoAllocateMdl"};
    const char *const etw[] = {"EtwRegister"};
    const char *const bcrypt[] = {"BCryptEncrypt", "BCryptGenRandom"};
    const char *const io_names[] = {"IoCallDriver", "IoCompleteRequest",
                                   "ObDereferenceObject", "ZwWaitForSingleObject"};
    const char *const systems[] = {"w95", "w95", "w98", "w98se", "me"};
    unsigned char b[1536], helper[1536];
    size_t i;
    char *missing;
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    image(b, 0, "test.sys", uses, COUNT(uses), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    CHECK("I1/I2 PE32 class matrix", run(&fs, &catalog, &missing, COUNT(args), args) == 1);
    CHECK("I2 native, WinWDM and option distinct",
          strstr(report(&fs), "I2 native: test.sys!Native") &&
          strstr(report(&fs), "I2 WinWDM: test.sys!Default") &&
          strstr(report(&fs), "WinWDM option: test.sys!Option | approximate WDM 1.20"));
    CHECK("I6/I8 missing and unchecked ordinals",
          missing && !strcmp(missing, "test.sys!Missing" N "test.sys!#17" N) &&
          !strcmp(fs.console, missing) && strstr(report(&fs), "I8 not checked: test.sys!#17"));
    CHECK("I7 dynamic lookups disclaimer", strstr(report(&fs), "Names looked up at run time"));
    InfConvFree(missing);
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    image(b, 0, "live.sys", pkg, COUNT(pkg), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    CHECK("I3 running NT live names and ordinals", target(&fs, "xp", "x86") == 0 &&
          fs.export_calls == 2 && strstr(report(&fs), "I2 native: live.sys!#17"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Manufacturer]" N "V=M" N "[M]" N "Only=I,HW" N
        "[I.NTamd64]" N "CopyFiles=@driver.sys,Aliases" N
        "[Aliases]" N "other.dll,packed.dat" N);
    image(b, 1, "other.dll", pkg, COUNT(pkg), 0);
    image(helper, 1, NULL, NULL, 0, 1);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    item(&fs, "/in/packed.dat", helper, sizeof(helper));
    CHECK("S3/I1/I4 x64 generic model through PE32+ and package exports", target(&fs, "xp", "x64") == 0 &&
          strstr(report(&fs), "I2 native: other.dll!Actual") &&
          strstr(report(&fs), "I2 native: other.dll!#17") && fs.export_calls == 0);
    CHECK("P1/I4 renamed PE images retain their source names in the package",
          find(&fs, "/out/packed.dat") && !find(&fs, "/out/other.dll"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    image(b, 0, "ntoskrnl.exe", mdl, COUNT(mdl), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    CHECK("I2 generated NT4 native name", target(&fs, "nt4", "x86") == 0 &&
          strstr(report(&fs), "I2 native: ntoskrnl.exe!IoAllocateMdl"));
    clear(&fs);

    for (i = 0; i < COUNT(systems); ++i) {
        int windows95 = i < 2;
        setup(&fs);
        if (windows95) {
            fs.system = "w95";
            fs.build = i == 0 ? 950 : 1212;
        }
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        image(b, 0, "ntoskrnl.exe", io_names, windows95 ? COUNT(io_names) : 1, 0);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        CHECK("I2 generated WinWDM kernel imports on 95 through Me",
              target(&fs, systems[i], "x86") == 0 &&
              strstr(report(&fs), "I2 WinWDM: ntoskrnl.exe!IoCallDriver"));
        if (windows95) {
            CHECK("I2 generated retail and OSR2 kernel imports",
                  strstr(report(&fs), i == 0 ? "I2 Windows 95 catalog profile: retail" :
                                               "I2 Windows 95 catalog profile: OSR2") &&
                  strstr(report(&fs), "I2 WinWDM: ntoskrnl.exe!IoCompleteRequest") &&
                  strstr(report(&fs), "I2 WinWDM: ntoskrnl.exe!ObDereferenceObject") &&
                  strstr(report(&fs), "I2 WinWDM: ntoskrnl.exe!ZwWaitForSingleObject"));
        }
        clear(&fs);
    }

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    image(b, 0, "cng.sys", bcrypt, COUNT(bcrypt), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("I8 Route A CNG uses the import name and identifies the stand-in",
          strstr(report(&fs), "cng.sys!BCryptEncrypt | NDIS 6.20 level (RDCCNG.SYS)") &&
          strstr(report(&fs), "missing: cng.sys!BCryptGenRandom"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    target(&fs, "w98se", "x86");
    CHECK("I8 Route A CNG option is absent on 98 SE",
          !strstr(report(&fs), "RDCCNG.SYS") && strstr(report(&fs), "not checked: cng.sys!BCryptEncrypt"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    image(b, 0, "ntoskrnl.exe", etw, COUNT(etw), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    CHECK("I2 generated 98 SE WDM 6.00 option", target(&fs, "w98se", "x86") == 3 &&
           strstr(report(&fs), "ntoskrnl.exe!EtwRegister | WDM 6.00 level"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    image(b, 0, "wdfldr.sys", pkg, COUNT(pkg), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    CHECK("I5 grouped missing KMDF", target(&fs, "w2k", "x86") == 1 &&
          strstr(report(&fs), "Missing functions:" N "wdfldr.sys!KMDF" N) &&
          !strstr(report(&fs), "wdfldr.sys!Actual"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    image(b, 1, "test.sys", uses, COUNT(uses), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    CHECK("I1 wrong machine warned", target(&fs, "xp", "x86") == 3 &&
          strstr(report(&fs), "image machine differs from target"));
    clear(&fs);
}

static int crlf_ascii(const char *s)
{
    size_t i;
    for (i = 0; s[i]; ++i)
        if ((unsigned char)s[i] > 126 || (s[i] == '\n' && (!i || s[i - 1] != '\r')) ||
            (s[i] == '\r' && s[i + 1] != '\n'))
            return 0;
    return i > 0;
}

/* Section 9.1: the log's key lines, a run failing part way, and none. */
static void debug_log(void)
{
    const InfConvModule modules[] = {{"test.sys", 1U << 10}};
    const InfConvName names[] = {
        {0, "Default", "----------W"}, {0, "Native", "----------N"},
        {0, "Option", "----------O"}
    };
    const InfConvCatalog catalog = {modules, COUNT(modules), names, COUNT(names)};
    const char *args[] = {"C:\\Tools\\infconvc.exe", "/in", "/os", "xp", "/out", "/out"};
    const char *const uses[] = {"Native", "Default", "Option", "Missing", "#17"};
    const char *const lines[] = {
        "tool: RDC INF Converter 1.3 build unversioned" N,
        "command: infconvc.exe <input folder> /os xp /out <output folder>" N,
        "system: 5.1 build 2600, NT, 32-bit, language 0409, ANSI code page 1252, "
            "Service Pack 3" N,
        "system-id: xp build 2600 x86" N,
        "target: xp x86, system chosen, architecture detected" N,
        "input: /in" N, "output: /out" N,
        "inf-version: dev.inf Signature Signature = \"$Windows NT$\"" N,
        "inf-version: dev.inf Class (none)" N,
        "inf-manufacturer: dev.inf Vendor = Models,NTx86.5.1" N,
        "models: dev.inf entry Vendor: considered Models (models), Models.NTx86.5.1 (empty)" N,
        "models: dev.inf entry Vendor: Windows match Models.NTx86.5.1; used Models; "
            "S3: the undecorated section" N,
        "model: dev.inf [Models] line 7 kept: install section Install" N,
        "file: Missing.dat -> Missing.dat missing" N,
        "warning: P5 missing file: Missing.dat" N,
        "rule: W5 dev.inf [DestinationDirs] line 14: DefaultDestDir=13 -> "
            "DefaultDestDir = 12 | driver store directory becomes drivers directory" N,
        "file: unused.txt skipped" N,
        "file: driver.sys -> driver.sys size 1536 sha256 ",
        "import: driver.sys test.sys!Native native, the target's table" N,
        "import: driver.sys test.sys!Default WinWDM by default" N,
        "import: driver.sys test.sys!Option WinWDM with the approximate WDM 1.20" N,
        "import: driver.sys test.sys!Missing missing" N,
        "import: driver.sys test.sys!#17 not checked" N,
        "file: dev.inf -> dev.inf size ",
        "exit: 1" N
    };
    const char *source = "[Version]" N "Signature = \"$Windows NT$\"" N
        "[Manufacturer]" N "Vendor = Models,NTx86.5.1" N "[Models.NTx86.5.1]" N
        "[Models]" N "Device = Install,USB\\VID_0001" N "[Install]" N
        "CopyFiles = @driver.sys,@Missing.dat" N ";" N ";" N ";" N
        "[DestinationDirs]" N "DefaultDestDir=13" N;
    unsigned char b[1536], digest[32];
    char sha[160], *first;
    const char *log, *at;
    size_t i;
    Fs fs;
    setup(&fs);
    fs.details = 1;
    string_file(&fs, "/in/dev.inf", source);
    string_file(&fs, "/in/unused.txt", "x");
    image(b, 0, "test.sys", uses, COUNT(uses), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    CHECK("9.1 logged run", run(&fs, &catalog, NULL, COUNT(args), args) == 1);
    log = text(&fs, "/out/INFCONV.LOG");
    for (i = 0, at = log; i < COUNT(lines); ++i) {
        const char *next = strstr(at, lines[i]);
        CHECK(lines[i], next != NULL);
        if (next)
            at = next;
    }
    WkSha256(source, strlen(source), digest);
    strcpy(sha, "inf: dev.inf size ");
    sprintf(sha + strlen(sha), "%u sha256 ", (unsigned)strlen(source));
    for (i = 0; i < 32; ++i)
        sprintf(sha + strlen(sha), "%02x", digest[i]);
    CHECK("9.1 INF size, hash and encoding", strstr(log, sha) &&
          strstr(strstr(log, sha), " encoding ANSI" N));
    CHECK("9.1 plain ASCII with CRLF", crlf_ascii(log));
    if (getenv("INFCONV_TEST_SHOW"))
        fprintf(stderr, "%s", log);
    CHECK("9.1 no other path of the machine", !strstr(log, "Tools") &&
          occurrences(log, "/in") == 1 && occurrences(log, "/out" N) == 1);
    first = malloc(strlen(log) + 1);
    if (!first)
        abort();
    strcpy(first, log);
    clear(&fs);

    setup(&fs);
    fs.details = 1;
    string_file(&fs, "/in/dev.inf", source);
    string_file(&fs, "/in/unused.txt", "x");
    item(&fs, "/in/driver.sys", b, sizeof(b));
    run(&fs, &catalog, NULL, COUNT(args), args);
    CHECK("9.1 deterministic order", !strcmp(first, text(&fs, "/out/INFCONV.LOG")));
    free(first);
    clear(&fs);

    /* Stopped before the output folder existed: beside /report. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC);
    item(&fs, "/rep", NULL, 0);
    {
        const char *failing[] = {"infconvc", "/in", "/os", "xp", "/arch", "x64",
                                 "/out", "/out", "/report", "/rep/copy.txt"};
        CHECK("9.1 failing run", run(&fs, NULL, NULL, COUNT(failing), failing) == 2 &&
              !find(&fs, "/out") && !find(&fs, "/rep/copy.txt"));
    }
    log = text(&fs, "/rep/INFCONV.LOG");
    CHECK("9.1 failing log beside /report", strstr(log, "target: xp x64, system chosen, "
          "architecture chosen" N) && strstr(log, "warning: S4 this INF has no models for x64: dev.inf" N) &&
          strstr(log, "error: No INF has models for the requested target." N "exit: 2" N) &&
          crlf_ascii(log) && strstr(fs.console, "Debug log: INFCONV.LOG beside the /report file."));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC);
    {
        const char *failing[] = {"infconvc", "/in", "/os", "xp", "/arch", "x64", "/out", "/out"};
        CHECK("9.1 no folder and no /report: no log",
              run(&fs, NULL, NULL, COUNT(failing), failing) == 2 && !find(&fs, "/out") &&
              !find(&fs, "/INFCONV.LOG") && strstr(fs.console, "No debug log"));
    }
    clear(&fs);
}

static void cli(void)
{
    Fs fs;
    const char *help[] = {"infconvc", "/?"};
    const char *args[] = {"infconvc", "/in", "/out", "/out"};
    const char *defaults[] = {"infconvc", "/in"};
    size_t i;
    setup(&fs);
    CHECK("CLI help exit and no system probe", run(&fs, NULL, NULL, COUNT(help), help) == 0 &&
          fs.system_calls == 0);
    for (i = 0; i < InfConvTargetCount; ++i)
        CHECK("CLI help target", strstr(fs.console, InfConvTargets[i].id));
    string_file(&fs, "/in/dev.inf", BASIC);
    item(&fs, "/out", NULL, 0);
    string_file(&fs, "/out/stays.txt", "unchanged");
    CHECK("P8 existing nonempty output refused", run(&fs, NULL, NULL, COUNT(args), args) == 2);
    CHECK("P8 refusal leaves output alone", !find(&fs, "/out/dev.inf") && !find(&fs, "/out/INFCONV.TXT"));
    args[3] = "/in/.";
    CHECK("P8 same folder refused", run(&fs, NULL, NULL, COUNT(args), args) == 2);
    args[3] = "/else/../in/new";
    CHECK("P8 descendant refused", run(&fs, NULL, NULL, COUNT(args), args) == 2 &&
          !find(&fs, "/in/new"));
    item(&fs, "/in-xp-x86", NULL, 0);
    CHECK("P8 default sibling with sequence", run(&fs, NULL, NULL, COUNT(defaults), defaults) == 0 &&
          find(&fs, "/in-xp-x86-2/dev.inf"));
    CHECK("CLI unsupported architecture", target(&fs, "w2k", "x64") == 2);
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@one.dat" N);
    string_file(&fs, "/in/one.dat", "data");
    fs.write_limit = 1;
    args[3] = "/parent/new";
    CHECK("Failed package write rolls back the package and keeps the log",
          run(&fs, NULL, NULL, COUNT(args), args) == 2 &&
          !find(&fs, "/parent/new/dev.inf") && !find(&fs, "/parent/new/one.dat") &&
          find(&fs, "/in/one.dat") && find(&fs, "/parent/new/INFCONV.LOG"));
    CHECK("9.1 a run failing part way logs as far as it got",
          strstr(text(&fs, "/parent/new/INFCONV.LOG"), "file: one.dat -> one.dat size 4") &&
          strstr(text(&fs, "/parent/new/INFCONV.LOG"),
                 "error: Could not write output file: dev.inf" N "exit: 2" N) &&
          strstr(fs.console, "Debug log: INFCONV.LOG in the output folder."));
    clear(&fs);
}

#define SUBDIR_FILE BASIC "CopyFiles=@a.dat" N "[SourceDisksNames]" N "1=Disk" N \
                    "[SourceDisksFiles]" N "a.dat=1,sub" N

/* Section 7 P8: the output folder and every folder made in it are checked
 * after they exist and held while files are written into them. */
static void containment(void)
{
    const char *args[] = {"infconvc", "/in", "/os", "xp", "/arch", "x86", "/out", "/out"};
    const char *pins;
    Fs fs;
    int pass;
    for (pass = 0; pass < 2; ++pass) {
        setup(&fs);
        fs.no_pin = pass;
        string_file(&fs, "/in/dev.inf", SUBDIR_FILE);
        item(&fs, "/in/sub", NULL, 0);
        string_file(&fs, "/in/sub/a.dat", "data");
        fs.link_from = "/out/sub";
        fs.link_to = "/in/sub";
        CHECK(pass ? "P8 a subfolder swapped for a link is refused (resolved path)" :
                     "P8 a subfolder swapped for a link is refused (pin)",
              run(&fs, NULL, NULL, COUNT(args), args) == 2 &&
              !find(&fs, "/in/sub/INFCONV.LOG") && !find(&fs, "/in/sub/dev.inf") &&
              !find(&fs, "/out/dev.inf") && !fs.linked &&
              strstr(fs.console, "is not a plain folder"));
        clear(&fs);

        setup(&fs);
        fs.no_pin = pass;
        string_file(&fs, "/in/dev.inf", SUBDIR_FILE);
        item(&fs, "/in/sub", NULL, 0);
        string_file(&fs, "/in/sub/a.dat", "data");
        item(&fs, "/in/x", NULL, 0);
        fs.link_from = "/out";
        fs.link_to = "/in/x";
        CHECK("P8 an output folder swapped for a link into the input is refused",
              run(&fs, NULL, NULL, COUNT(args), args) == 2 &&
              !find(&fs, "/in/x/dev.inf") && !find(&fs, "/in/x/sub") &&
              !find(&fs, "/in/x/INFCONV.LOG") && !fs.linked &&
              strstr(fs.console, "is not a plain folder"));
        clear(&fs);
    }

    setup(&fs);
    string_file(&fs, "/in/dev.inf", SUBDIR_FILE);
    string_file(&fs, "/in/sub/a.dat", "data");
    fs.unresolved = "/out";
    CHECK("P8 an output folder that does not resolve is refused, nothing written",
          run(&fs, NULL, NULL, COUNT(args), args) == 2 && !find(&fs, "/out") &&
          strstr(fs.console, "Output must be outside the driver folder."));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", SUBDIR_FILE);
    string_file(&fs, "/in/sub/a.dat", "data");
    fs.unresolved = "/out/sub";
    CHECK("P8 an output path that stops resolving is refused and rolled back",
          run(&fs, NULL, NULL, COUNT(args), args) == 2 && !find(&fs, "/out/sub") &&
          !find(&fs, "/out/dev.inf") && !find(&fs, "/out/sub/a.dat"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", SUBDIR_FILE);
    string_file(&fs, "/in/sub/a.dat", "data");
    fs.pin_fail = "/out/sub";
    CHECK("P8 a folder that cannot be held is refused",
          run(&fs, NULL, NULL, COUNT(args), args) == 2 && !find(&fs, "/out/sub") &&
          !find(&fs, "/out/dev.inf"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", SUBDIR_FILE);
    string_file(&fs, "/in/sub/a.dat", "data");
    CHECK("P8 a package is written into held folders",
          run(&fs, NULL, NULL, COUNT(args), args) == 0 && find(&fs, "/out/sub/a.dat"));
    CHECK("P8 the output folder and its subfolder are held, then released once",
          !strcmp(fs.trace, "pin /out;pin /out/sub;unpin;"));
    clear(&fs);

    /* Files go while their folders are held; folders only after release. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", SUBDIR_FILE);
    string_file(&fs, "/in/sub/a.dat", "data");
    fs.write_limit = 1;
    args[7] = "/parent/new";
    CHECK("P8 a failed write rolls back inside held folders",
          run(&fs, NULL, NULL, COUNT(args), args) == 2 &&
          !find(&fs, "/parent/new/sub/a.dat") && !find(&fs, "/parent/new/sub") &&
          find(&fs, "/parent/new/INFCONV.LOG"));
    pins = strstr(fs.trace, "unpin;");
    CHECK("P8 rollback order: files, release, folders",
          pins && strstr(fs.trace, "rm /parent/new/sub/a.dat;") &&
          strstr(fs.trace, "rm /parent/new/sub/a.dat;") < pins &&
          strstr(fs.trace, "rm /parent/new/sub;") > pins);
    args[7] = "/out";
    clear(&fs);
}

#define X64_MODELS "[Manufacturer]" N "V=M" N "[M]" N "Only=I,HW" N

/* S3: the x64 probe of a plain section visits each section once, and a
 * probe cut short is not a pass. */
static void needs_probe(void)
{
    unsigned char good[1536], bad[1536];
    char *src = malloc(65536), *p;
    int i;
    Fs fs;
    if (!src)
        abort();
    image(good, 1, NULL, NULL, 0, 0);
    image(bad, 0, NULL, NULL, 0, 0);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", X64_MODELS
        "[I]" N "CopyFiles=@good.sys" N "Needs=A" N
        "[A]" N "Needs=B" N "[B]" N "Needs=A" N "CopyFiles=@deep.sys" N);
    item(&fs, "/in/good.sys", good, sizeof(good));
    item(&fs, "/in/deep.sys", good, sizeof(good));
    fs.count_path = "/in/deep.sys";
    CHECK("S3 a Needs cycle is probed once", target(&fs, "xp", "x64") == 0 &&
          find(&fs, "/out/deep.sys") && fs.reads == 2);
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", X64_MODELS
        "[I]" N "CopyFiles=@good.sys" N "Needs=A,B" N
        "[A]" N "Needs=D" N "[B]" N "Needs=D" N "[D]" N "CopyFiles=@shared.sys" N);
    item(&fs, "/in/good.sys", good, sizeof(good));
    item(&fs, "/in/shared.sys", good, sizeof(good));
    fs.count_path = "/in/shared.sys";
    CHECK("S3 a shared Needs dependency is probed once", target(&fs, "xp", "x64") == 0 &&
          find(&fs, "/out/shared.sys") && fs.reads == 2);
    clear(&fs);

    /* Past the old cutoff of 16: a PE32 image there still fails the probe,
     * and a PE32+ one there passes it. */
    for (i = 0; i < 2; ++i) {
        p = src + sprintf(src, X64_MODELS "[I]" N "CopyFiles=@good.sys" N "Needs=L1" N);
        {
            int level;
            for (level = 1; level < 20; ++level)
                p += sprintf(p, "[L%d]" N "Needs=L%d" N, level, level + 1);
            sprintf(p, "[L20]" N "CopyFiles=@last.sys" N);
        }
        setup(&fs);
        string_file(&fs, "/in/dev.inf", src);
        item(&fs, "/in/good.sys", good, sizeof(good));
        item(&fs, "/in/last.sys", i ? good : bad, sizeof(good));
        if (i)
            CHECK("S3 a PE32+ image 20 Needs deep passes the probe",
                  target(&fs, "xp", "x64") == 0 && find(&fs, "/out/last.sys"));
        else
            CHECK("S3 a PE32 image 20 Needs deep fails the probe",
                  target(&fs, "xp", "x64") == 2 && !find(&fs, "/out/dev.inf"));
        clear(&fs);
    }

    /* The package takes good.sys from the cabinet the source disk names;
     * the loose PE32+ copy beside it is not what is shipped, so the probe
     * does not pass on it. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", X64_MODELS "[I]" N "CopyFiles=@good.sys" N
        "[SourceDisksNames]" N "1=\"Disk\",m.cab,," N "[SourceDisksFiles]" N "good.sys=1" N);
    item(&fs, "/in/good.sys", good, sizeof(good));
    string_file(&fs, "/in/m.cab", "MSCF cabinet");
    CHECK("S3 an image the package takes from a cabinet is not probed from a loose copy",
          target(&fs, "xp", "x64") == 2 && !find(&fs, "/out/dev.inf"));
    clear(&fs);

    /* A refused tag path: the package takes the loose file, and the probe
     * reads that same file. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", X64_MODELS "[I]" N "CopyFiles=@good.sys" N
        "[SourceDisksNames]" N "1=\"Disk\",..\\m.cab,," N "[SourceDisksFiles]" N "good.sys=1" N);
    item(&fs, "/in/good.sys", good, sizeof(good));
    CHECK("S3 with a refused tag path the probe reads the loose file the package takes",
          target(&fs, "xp", "x64") != 2 && find(&fs, "/out/good.sys") &&
          strstr(report(&fs), "P3 refused tag path"));
    clear(&fs);

    p = src + sprintf(src, X64_MODELS "[I]" N "CopyFiles=@good.sys" N "Needs=L1" N);
    for (i = 1; i < 200; ++i)
        p += sprintf(p, "[L%d]" N "Needs=L%d" N, i, i + 1);
    sprintf(p, "[L200]" N "CopyFiles=@good.sys" N);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", src);
    item(&fs, "/in/good.sys", good, sizeof(good));
    CHECK("S3 a probe cut short by Needs depth is not a pass",
          target(&fs, "xp", "x64") == 2 && !find(&fs, "/out/dev.inf") &&
          strstr(fs.console, "S3 Needs nested too deep"));
    clear(&fs);
    free(src);
}

/* W17: in the ASCII form a file or folder name the package copies may not
 * change, or the INF would name files the package does not hold. */
static void ascii_names(void)
{
    static const char *const inputs[] = {
        BASIC "CopyFiles=@caf\xc3\xa9.dat" N,
        BASIC "CopyFiles=@a.dat" N "[SourceDisksNames]" N "1=Disk,,,d\xc3\xa9v" N
            "[SourceDisksFiles]" N "a.dat=1" N,
        BASIC "CopyFiles=@a.dat" N "[SourceDisksNames]" N "1=Disk" N
            "[SourceDisksFiles]" N "a.dat=1,d\xc3\xa9v" N,
        BASIC "CopyFiles=@%Name%" N "[Strings]" N "Name=caf\xc3\xa9.dat" N,
        BASIC "CopyFiles=@a.dat" N "[SourceDisksNames]" N "1=Disk,,,%Dir%" N
            "[SourceDisksFiles]" N "a.dat=1" N "[Strings]" N "Dir=d\xc3\xa9v" N
    };
    static const char *const labels[] = {
        "W17 refused: a direct file name", "W17 refused: a disk path",
        "W17 refused: a source subfolder", "W17 refused: a [Strings] file name",
        "W17 refused: a [Strings] disk path"
    };
    const char *args[] = {"infconvc", "/in", "/os", "w2k", "/out", "/out", "/unicode"};
    size_t i;
    Fs fs;
    for (i = 0; i < COUNT(inputs); ++i) {
        setup(&fs);
        encoded(&fs, "/in/dev.inf", U8_BOM, inputs[i]);
        string_file(&fs, "/in/caf\xe9.dat", "accented");
        item(&fs, "/in/d\xe9v", NULL, 0);
        string_file(&fs, "/in/d\xe9v/a.dat", "in folder");
        CHECK(labels[i], target(&fs, "xp", "x86") == 2 && !find(&fs, "/out") &&
              strstr(fs.console, "W17 the plain ASCII form would change the name"));
        clear(&fs);
    }
    setup(&fs);
    encoded(&fs, "/in/dev.inf", U8_BOM, inputs[3]);
    string_file(&fs, "/in/caf\xe9.dat", "accented");
    CHECK("W17 /unicode keeps the accented name and copies it",
          run(&fs, NULL, NULL, COUNT(args), args) == 0 && find(&fs, "/out/caf\xe9.dat"));
    clear(&fs);
    setup(&fs);
    encoded(&fs, "/in/dev.inf", U8_BOM, BASIC "CopyFiles=@%Name%" N "[Strings]" N
            "Name=plain.dat" N "Desc=caf\xc3\xa9" N);
    string_file(&fs, "/in/plain.dat", "plain");
    CHECK("W17 a token whose value is ASCII stays as it is",
          target(&fs, "xp", "x86") == 0 && find(&fs, "/out/plain.dat") &&
          strstr(inf(&fs), "CopyFiles=@%Name%" N) && strstr(inf(&fs), "Desc=cafe" N));
    clear(&fs);
}

/* S8/P1: a file-list section reached first through Needs, then named by
 * CopyFiles, still has its files copied; and in the other order. */
static void needs_copylist(void)
{
    static const char *const inputs[] = {
        BASIC "Needs=Shared,Second" N "[Second]" N "CopyFiles=Shared" N
            "[Shared]" N "a.dat" N,
        BASIC "CopyFiles=Shared" N "Needs=Shared" N "[Shared]" N "a.dat" N
    };
    size_t i;
    Fs fs;
    for (i = 0; i < COUNT(inputs); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", inputs[i]);
        string_file(&fs, "/in/a.dat", "listed bytes");
        CHECK(i ? "S8 CopyFiles then Needs: the list's file is copied" :
                  "S8 Needs then CopyFiles: the list's file is copied",
              target(&fs, "xp", "x86") == 0);
        same(&fs, "/out/a.dat", "listed bytes", 12, "S8 the list's file bytes");
        CHECK("S8 the list section is written once",
              strstr(inf(&fs), "[Shared]" N "a.dat" N) &&
              !strstr(strstr(inf(&fs), "[Shared]") + 1, "a.dat" N "a.dat"));
        CHECK("S8 a section after the requeued list is still written",
              i || strstr(inf(&fs), "[Second]" N "CopyFiles=Shared" N));
        clear(&fs);
    }
}

/* P8/9.1: a /report path inside the driver folder is refused, and the
 * failing run writes nothing there, not even its log beside that path. */
static void report_inside_input(void)
{
    const char *args[] = {"infconvc", "/in", "/os", "xp", "/arch", "x86",
                          "/out", "/out", "/report", "/in/sub/copy.txt"};
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC);
    item(&fs, "/in/sub", NULL, 0);
    CHECK("9.1 a /report path inside the driver folder is refused",
          run(&fs, NULL, NULL, COUNT(args), args) == 2);
    CHECK("9.1 no log is written beside a refused /report path",
          !find(&fs, "/in/sub/INFCONV.LOG") && !find(&fs, "/in/sub/copy.txt"));
    clear(&fs);
}

/* P8/9.1: the report copy's folder and the failure log's folder are held
 * from their last resolution to the write, so a folder swapped for a link
 * into the driver folder in between takes nothing there. */
static void report_folder_held(void)
{
    const char *args[] = {"infconvc", "/in", "/os", "xp", "/arch", "x86",
                          "/out", "/out", "/report", "/rep/copy.txt"};
    Fs fs;
    int pass;
    for (pass = 0; pass < 2; ++pass) {
        setup(&fs);
        /* pass 0 converts and writes the report copy; pass 1 stops before
         * the output folder exists and writes the log beside the copy. */
        string_file(&fs, "/in/dev.inf", pass ? "[Version]" N "Signature=\"$Windows NT$\"" N : BASIC);
        item(&fs, "/rep", NULL, 0);
        item(&fs, "/in/x", NULL, 0);
        fs.link_from = "/rep";
        fs.link_to = "/in/x";
        fs.swap_on_write = 1;
        if (pass) {
            CHECK("9.1 the failure log's folder is held through the write",
                  run(&fs, NULL, NULL, COUNT(args), args) == 2 &&
                  find(&fs, "/rep/INFCONV.LOG") && !find(&fs, "/in/x/INFCONV.LOG"));
        } else {
            CHECK("9.1 the report copy's folder is held through the write",
                  run(&fs, NULL, NULL, COUNT(args), args) != 2 &&
                  find(&fs, "/rep/copy.txt") && !find(&fs, "/in/x/copy.txt"));
        }
        clear(&fs);
    }
}

/* The text of section NAME in TEXT, up to the next section, or "". */
static char section_text[8192];
static const char *section_of(const char *text, const char *name)
{
    char head[128];
    const char *p, *end;
    size_t n;
    sprintf(head, "[%s]" N, name);
    p = strstr(text, head);
    if (!p)
        return "";
    p += strlen(head);
    end = strstr(p, N "[");
    n = end ? (size_t)(end - p) + 2 : strlen(p);
    if (n >= sizeof(section_text))
        n = sizeof(section_text) - 1;
    memcpy(section_text, p, n);
    section_text[n] = 0;
    return section_text;
}

/* W19/W20: on 98 SE and Me all section names fit in 31 characters.
 * The folded AddReg line carries the renamed section and the loader. */
#define LONG_9X "[Version]" N "Signature = \"$Windows NT$\"" N \
    "[Manufacturer]" N "Vendor = Models" N \
    "[Models]" N "Device = Install_section_name_x86,USB\\VID_0001" N \
    "[Install_section_name_x86]" N "AddReg = First.reg," N \
    "AddReg = Very_long_maker_registry_section_name.reg" N "CopyFiles = @wdm.sys" N \
    "[Install_section_name_x86.Services]" N "AddService = Wdm,2,Wdm.Service" N \
    "[Wdm.Service]" N "ServiceBinary = %12%\\wdm.sys" N \
    "[First.reg]" N "HKR,,A,,1" N "[Very_long_maker_registry_section_name.reg]" N "HKR,,B,,2" N

static void names_9x(void)
{
    static const char *const systems[] = {"w98se", "me"};
    char first[16384], short_ref[64];
    const char *install, *p;
    size_t i, longest;
    Fs fs;
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", LONG_9X);
        item(&fs, "/in/wdm.sys", "image", 5);
        CHECK("W19 the converted fixture is written with existing warnings", target(&fs, systems[i], "x86") == 3);
        CHECK("W19 the added registry section has a short name",
              !strstr(inf(&fs), "Install_section_name_x86.INFCONV.Reg") &&
              strstr(inf(&fs), header_of(dp_name("Install_section_name_x86", ".INFCONV.Reg"))));
        longest = 0;
        for (p = inf(&fs); (p = strstr(p, N "[")) != NULL; p += 3) {
            size_t n = strcspn(p + 3, "]");
            if (n > longest)
                longest = n;
        }
        CHECK("W19 no section name is longer than 31", longest <= 31);
        CHECK("W19 the maker's long name and replacement are reported",
              strstr(report(&fs), "Very_long_maker_registry_section_name.reg -> DP") &&
              strstr(report(&fs), "short 9x section name"));
        strcpy(short_ref, dp_name("Very_long_maker_registry_section_name.reg", ".INFCONV.Section"));
        CHECK("W19 the shortened registry section keeps its contents",
              strstr(section_of(inf(&fs), short_ref), "HKR,,B,,2"));
        install = section_of(inf(&fs), "Install_section_name_x86");
        CHECK("W20 one AddReg line in the install section", occurrences(install, "AddReg") == 1);
        CHECK("W20 the one AddReg line names both sections and the loader section",
              strstr(install, "AddReg = First.reg,DP") && strstr(install, short_ref) &&
              strstr(install, dp_name("Install_section_name_x86", ".INFCONV.Reg")));
        CHECK("W20 the fold is reported", strstr(report(&fs), "W20 [Install_section_name_x86]"));
        strcpy(first, inf(&fs));
        clear(&fs);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", LONG_9X);
        item(&fs, "/in/wdm.sys", "image", 5);
        target(&fs, systems[i], "x86");
        CHECK("W19 the short name is the same on every run", !strcmp(first, inf(&fs)));
        clear(&fs);
    }
    /* A maker section that has the added section's name: the added one
     * takes _2. */
    {
        char text[2048], taken[40], second[48];
        strcpy(taken, dp_name("Inst_name_is_19char", ".INFCONV.Reg"));
        sprintf(second, "[%s_2]", taken);
        sprintf(text, "[Version]" N "Signature = \"$Windows NT$\"" N
            "[Manufacturer]" N "Vendor = Models" N "[Models]" N "Device = Inst_name_is_19char,USB\\VID_0001" N
            "[Inst_name_is_19char]" N "AddReg = %s" N "[%s]" N "HKR,,A,,1" N
            "[Inst_name_is_19char.Services]" N "AddService = Wdm,2,Wdm.Service" N
            "[Wdm.Service]" N "ServiceBinary = %%12%%\\wdm.sys" N, taken, taken);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", text);
        item(&fs, "/in/wdm.sys", "image", 5);
        target(&fs, "me", "x86");
        CHECK("W19 a name the maker has is not taken by an added section",
              strstr(inf(&fs), second) && occurrences(inf(&fs), header_of(taken)) == 1);
        clear(&fs);
    }

    /* NT keeps the maker's lines and names as they are. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", LONG_9X);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "xp", "x86");
    CHECK("W20 an NT target keeps both AddReg lines",
          occurrences(section_of(inf(&fs), "Install_section_name_x86"), "AddReg") == 2 &&
          !strstr(report(&fs), "W19"));
    clear(&fs);
}

/* W21: an INF over what 98 SE's and Me's SETUPX read, by size or by lines,
 * is reported on a 9x target, not on NT, and a small one is not. */
static void large_9x(void)
{
    /* 5,200 lines in under 60 KB; 900 long lines over 60 KB; a small one. */
    static const struct { int lines, width; } cases[] = {{5200, 0}, {900, 80}, {100, 0}};
    char *input = malloc(200000), *p;
    size_t i;
    int j;
    Fs fs;
    if (!input)
        abort();
    for (i = 0; i < COUNT(cases); ++i) {
        p = input + sprintf(input, "%s", BASIC "AddReg = Big.reg" N "[Big.reg]" N);
        for (j = 0; j < cases[i].lines; ++j)
            p += cases[i].width ? sprintf(p, "HKR,,V%05d,,%0*d" N, j, cases[i].width, j) :
                                  sprintf(p, "HKR,,A" N);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        target(&fs, "w98se", "x86");
        if (i < 2)
            CHECK(i ? "W21 an INF over 60 KB is reported on 98 SE" :
                      "W21 an INF over 5,000 lines in under 60 KB is reported on 98 SE",
                  strstr(report(&fs), "W21 INF exceeds the conservative bounds") &&
                  (i || strlen(inf(&fs)) < 61440));
        else
            CHECK("W21 a small INF is not reported", !strstr(report(&fs), "W21"));
        clear(&fs);
        if (i < 2) {
            setup(&fs);
            string_file(&fs, "/in/dev.inf", input);
            target(&fs, "xp", "x86");
            CHECK("W21 an NT target is not reported", !strstr(report(&fs), "W21"));
            clear(&fs);
        }
    }
    free(input);
}

/* The hash generated_section takes of a base name. */
static unsigned long name_hash(const char *base)
{
    unsigned long h = 2166136261UL;
    for (; *base; ++base)
        h = ((h ^ (unsigned char)(*base >= 'A' && *base <= 'Z' ? *base + 32 : *base)) * 16777619UL) & 0xffffffffUL;
    return h;
}

/* W19: the name generated_section gives the section with ROLE (its suffix)
 * that serves BASE, when nothing has it yet: DP and 8 hex digits. */
static const char *dp_name(const char *base, const char *role)
{
    static char names[4][40];
    static int next;
    char both[256];
    char *out = names[next++ & 3];
    sprintf(both, "%s%s", base, role);
    sprintf(out, "DP%08lX", name_hash(both));
    return out;
}

#define W9_HEAD "[Version]" N "Signature = \"$Windows NT$\"" N \
    "[Manufacturer]" N "Vendor = Models" N "[Models]" N
#define W9_SERVICE(x) "[" x ".Services]" N "AddService = Wdm,2,Wdm.Service" N
/* a sprintf format: %% is one % */
#define W9_TAIL "[Wdm.Service]" N "ServiceBinary = %%12%%\\wdm.sys" N

/* W19 as written: a name within 31 bytes of UTF-8 that the ASCII form makes
 * longer (U+00AE -> (R)) counts at its written length. */
static void names_written_9x(void)
{
    char input[2048], first[16384], name[64];
    Fs fs;
    /* The maker's 29 characters and U+00AE: 31 bytes held, 32 written. */
    sprintf(input, "\xEF\xBB\xBF" W9_HEAD "Device = Inst,USB\\VID_0001" N "[Inst]" N
            "AddReg = Registry_values_name_29chars_\xC2\xAE" N W9_SERVICE("Inst")
            "[Registry_values_name_29chars_\xC2\xAE]" N "HKR,,A,,1" N W9_TAIL);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    CHECK("W19 a maker name 32 characters as written is reported",
          strstr(report(&fs), "short 9x section name"));
    clear(&fs);
    /* An install section of 17 characters and U+00AE: <name>.INFCONV.Reg is
     * 31 bytes held, 32 written, so the added section takes the short form. */
    sprintf(input, "\xEF\xBB\xBF" W9_HEAD "Device = Install_name_17ch\xC2\xAE,USB\\VID_0001" N
            "[Install_name_17ch\xC2\xAE]" N "AddReg = A.reg" N "[A.reg]" N "HKR,,A,,1" N
            W9_SERVICE("Install_name_17ch\xC2\xAE") W9_TAIL);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    CHECK("W19 an added name 32 characters as written takes the short form",
          !strstr(inf(&fs), "(R).INFCONV.Reg]") && strstr(inf(&fs), "[DP"));
    clear(&fs);
    /* A maker install section that 9x writes under the short name the added
     * section would take: the added one takes .2, on every run. */
    strcpy(name, dp_name("Long_install_section_name_x86", ".INFCONV.Reg"));
    sprintf(input, W9_HEAD "Device = Long_install_section_name_x86,USB\\VID_0001" N
            "Other = %s,USB\\VID_0002" N
            "[Long_install_section_name_x86]" N "AddReg = A.reg" N
            W9_SERVICE("Long_install_section_name_x86")
            "[%s.NTx86]" N "AddReg = B.reg" N "[A.reg]" N "HKR,,A,,1" N "[B.reg]" N "HKR,,B,,1" N
            W9_TAIL, name, name);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    {
        char header[80], second[80];
        sprintf(header, N "[%s]" N, name);
        sprintf(second, N "[%s_2]" N, name);
        CHECK("W19 an added name never repeats a maker section's written name",
              occurrences(inf(&fs), header) == 1 && strstr(inf(&fs), second));
    }
    strcpy(first, inf(&fs));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    CHECK("W19 the .2 fallback is the same on every run", !strcmp(first, inf(&fs)));
    clear(&fs);
}

/* W20 for each list item: lines interleaved with other keys, repeated,
 * with empty names, folded into the first line on 98 SE and kept on XP;
 * UpdateCfgSys repeated is reported and not folded; a CopyFiles group with
 * a single file (written or through a string) is kept in its order. */
static void items_9x(void)
{
    static const char *const keys[] = {
        "AddReg", "DelReg", "CopyFiles", "DelFiles", "RenFiles", "UpdateInis",
        "UpdateIniFields", "Ini2Reg", "LogConfig"
    };
    char input[2048], folded[128];
    const char *install;
    size_t i;
    Fs fs;
    for (i = 0; i < COUNT(keys); ++i) {
        sprintf(input, BASIC "%s = One," N "Reboot = 1" N "%s = ,Two" N "%s = Three" N
                "[One]" N "a.dat" N "[Two]" N "a.dat" N "[Three]" N "a.dat" N,
                keys[i], keys[i], keys[i]);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        target(&fs, "w98se", "x86");
        install = section_of(inf(&fs), "Install");
        sprintf(folded, "%s = One,Two,Three" N, keys[i]);
        CHECK("W20 a list item's lines are folded into its first line on 98 SE",
              strstr(install, folded) && occurrences(install, keys[i]) == 1 &&
              strstr(install, "Reboot = 1"));
        clear(&fs);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        target(&fs, "xp", "x86");
        CHECK("W20 an NT target keeps a list item's lines",
              occurrences(section_of(inf(&fs), "Install"), "Three") == 1 &&
              !strstr(section_of(inf(&fs), "Install"), folded));
        clear(&fs);
    }
    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "UpdateCfgSys = Cfg1" N "UpdateCfgSys = Cfg2" N
                "[Cfg1]" N "[Cfg2]" N);
    target(&fs, "w98se", "x86");
    CHECK("W20 a repeated single-section item is reported, not folded",
          occurrences(section_of(inf(&fs), "Install"), "UpdateCfgSys") == 2 &&
          strstr(report(&fs), "W20 the 9x setup engine reads one line of this item"));
    clear(&fs);
    for (i = 0; i < 2; ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", i ?
            BASIC "CopyFiles = ListA" N "CopyFiles = %one%,ListB" N "[ListA]" N "a.dat" N "[ListB]" N "a.dat" N
                  "[Strings]" N "one = \"@a.dat\"" N :
            BASIC "CopyFiles = ListA" N "CopyFiles = @a.dat,ListB" N "[ListA]" N "a.dat" N "[ListB]" N "a.dat" N);
        string_file(&fs, "/in/a.dat", "data");
        target(&fs, "w98se", "x86");
        install = section_of(inf(&fs), "Install");
        CHECK(i ? "W20 a CopyFiles group with a single file through a string is kept in order" :
                  "W20 a CopyFiles group with a single file is kept in order",
              strstr(install, "CopyFiles = ListA" N) && strstr(install, i ? "%one%,ListB" : "@a.dat,ListB") &&
              occurrences(report(&fs), "lines with a single file (@file) are kept as written") == 1);
        clear(&fs);
    }
}

/* W21 on Me: more than 700 sections in an INF under both size bounds. */
static void sections_me(void)
{
    char *input = malloc(100000), *p;
    int j;
    Fs fs;
    if (!input)
        abort();
    /* 750 install sections, each its own model line. */
    p = input + sprintf(input, "[Version]" N "Signature = \"$Windows NT$\"" N
                        "[Manufacturer]" N "Vendor = Models" N "[Models]" N);
    for (j = 0; j < 750; ++j)
        p += sprintf(p, "D%d = I%d,PCI\\VEN_1&DEV_%d" N, j, j, j);
    for (j = 0; j < 750; ++j)
        p += sprintf(p, "[I%d]" N "AddReg = A" N, j);
    p += sprintf(p, "[A]" N "HKR,,A" N);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "me", "x86");
    CHECK("W21 more than 700 sections is reported on Me under both size bounds",
          strstr(report(&fs), "W21 more than 700 sections") &&
          !strstr(report(&fs), "W21 INF exceeds") && strlen(inf(&fs)) < 61440);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    CHECK("W21 the section count is not reported on 98 SE", !strstr(report(&fs), "W21"));
    clear(&fs);
    free(input);
}

/* S5/W9: a models section that names itself as an install section, here
 * the second of two decorated models sections written under one name, is
 * refused, not converted with a lost or empty name. */
static void models_as_install(void)
{
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", "[Version]" N "Signature = \"$Windows NT$\"" N
        "[Manufacturer]" N "A = Models,NTx86" N "B = Models,NT" N "[Models]" N
        "[Models.NTx86]" N "Dev1 = Inst,USB\\VID_0001" N
        "[Models.NT]" N "Dev2 = Models.NT,USB\\VID_0002" N
        "[Inst]" N "AddReg = A.reg" N "[A.reg]" N "HKR,,A,,1" N
        "[Models.NT.Services]" N "AddService = Wdm,2,Wdm.Service" N
        "[Wdm.Service]" N "ServiceBinary = %12%\\wdm.sys" N);
    item(&fs, "/in/wdm.sys", "image", 5);
    CHECK("S5 a models section used as its own install section is refused",
          target(&fs, "w98se", "x86") == 2 && !find(&fs, "/out/dev.inf") &&
          strstr(fs.console, "also an install section"));
    clear(&fs);
}

/* W19 as written inside a quoted run: U+201C is written "" there (two
 * characters), so a name of 28 characters, a quote, U+201C and a quote
 * (31 held as counted outside quotes, 32 written) is reported. */
static void names_quoted_9x(void)
{
    char input[2048];
    Fs fs;
    sprintf(input, "\xEF\xBB\xBF" W9_HEAD "Device = Inst,USB\\VID_0001" N "[Inst]" N
            "AddReg = Registry_values_named_28char\"\xE2\x80\x9C\"" N W9_SERVICE("Inst")
            "[Registry_values_named_28char\"\xE2\x80\x9C\"]" N "HKR,,A,,1" N W9_TAIL);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    CHECK("W19 a name 32 characters as written inside quotes is reported",
          strstr(report(&fs), "short 9x section name"));
    clear(&fs);
}

/* W19: with the short name and .2 to .1000 all taken, the added section
 * takes .1001 and the loader registration is still written. */
static void names_exhausted_9x(void)
{
    char *input = malloc(200000), *p, stem[40];
    int j;
    Fs fs;
    if (!input)
        abort();
    strcpy(stem, dp_name("Long_install_section_name_x86", ".INFCONV.Reg"));
    p = input + sprintf(input, W9_HEAD "Device = Long_install_section_name_x86,USB\\VID_0001" N
                        "[Long_install_section_name_x86]" N "AddReg = A.reg" N
                        W9_SERVICE("Long_install_section_name_x86") "[A.reg]" N "HKR,,A,,1" N W9_TAIL);
    p += sprintf(p, "[%s]" N, stem);
    for (j = 2; j <= 1000; ++j)
        p += sprintf(p, "[%s_%d]" N, stem, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    sprintf(stem + strlen(stem), "_1001]");
    CHECK("W19 the added section takes the first free suffix past 1000",
          strstr(inf(&fs), stem) && strstr(inf(&fs), "DevLoader,,*ntkern"));
    clear(&fs);
    free(input);
}

/* W20 on 60,000 lines of keys that are no item: quick. */
static void many_keys_9x(void)
{
    char *input = malloc(1500000), *p;
    int j;
    clock_t start;
    double elapsed;
    Fs fs;
    if (!input)
        abort();
    p = input + sprintf(input, "%s", BASIC);
    for (j = 0; j < 60000; ++j)
        p += sprintf(p, "Key%05d = 1" N, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    start = clock();
    target(&fs, "w98se", "x86");
    elapsed = (double)(clock() - start) / CLOCKS_PER_SEC;
    CHECK("W20 60,000 keys that are no item are passed over quickly", elapsed < 1.0);
    printf("W20 60,000 keys: %.3f seconds\n", elapsed);
    clear(&fs);
    free(input);
}

/* W20: the longest item line written for 9x (INF_LINE_9X in the core). */
#define LINE_9X 250

/* An install section Inst whose AddReg line names 12 sections R00.. and,
 * with ",<DP name>" (11) added by W9, is TOTAL characters long. */
static void long_addreg(char *input, size_t total)
{
    char line[1024], *p;
    size_t room = total - 11 - strlen("AddReg = ") - 11, base = room / 12, extra = room % 12, i, n;
    p = line + sprintf(line, "AddReg = ");
    for (i = 0; i < 12; ++i) {
        n = base + (i < extra ? 1 : 0);
        p += sprintf(p, "%sR%02u", i ? "," : "", (unsigned)i);
        memset(p, 'x', n - 3);
        p += n - 3;
    }
    *p = 0;
    p = input + sprintf(input, W9_HEAD "Device = Inst,USB\\VID_0001" N "[Inst]" N "%s" N
                        W9_SERVICE("Inst"), line);
    for (i = 0; i < 12; ++i) {
        n = base + (i < extra ? 1 : 0);
        p += sprintf(p, "[R%02u", (unsigned)i);
        memset(p, 'x', n - 3);
        p += n - 3;
        p += sprintf(p, "]" N "HKR,,V%02u,,1" N, (unsigned)i);
    }
    sprintf(p, W9_TAIL);
}

/* The longest line of TEXT, without its line end. */
static size_t longest_line(const char *text)
{
    size_t longest = 0, n;
    while (*text) {
        n = strcspn(text, "\r\n");
        if (n > longest)
            longest = n;
        text += n;
        while (*text == '\r' || *text == '\n')
            ++text;
    }
    return longest;
}

/* W20: an AddReg line of LINE_9X characters as written (with the loader)
 * stays whole; one character more keeps the names that fit and joins the
 * rest into one added section, their lines in order, with the loader still
 * on the line and every name within W19. CopyFiles lists for one folder are
 * joined; for different folders the line is reported. */
static void long_lines_9x(void)
{
    char input[8192];
    const char *install, *joined;
    char *name;
    Fs fs;
    int i;
    long_addreg(input, LINE_9X);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    install = section_of(inf(&fs), "Inst");
    CHECK("W20 a line of 250 characters with the loader stays whole",
          !strstr(inf(&fs), dp_name("Inst", ".INFCONV.Add")) &&
          strstr(install, dp_name("Inst", ".INFCONV.Reg")) &&
          longest_line(install) == LINE_9X);
    clear(&fs);
    long_addreg(input, LINE_9X + 1);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    install = section_of(inf(&fs), "Inst");
    CHECK("W20 a line of 251 characters is cut to what the engine reads",
          longest_line(install) <= LINE_9X && strstr(install, dp_name("Inst", ".INFCONV.Add")) &&
          strstr(install, dp_name("Inst", ".INFCONV.Reg")) && strstr(install, "AddReg = R00"));
    name = strstr(inf(&fs), header_of(dp_name("Inst", ".INFCONV.Add")));
    CHECK("W20 the joined section is written with a name within W19", name != NULL);
    joined = name ? section_of(inf(&fs), dp_name("Inst", ".INFCONV.Add")) : "";
    /* section_of's buffer is reused: keep this one. */
    joined = strcpy(input, joined);
    {
        /* Exactly the lines of the sections the cut line no longer names,
         * in their order. */
        char expected[1024] = "", tag[8], line_text[1024];
        strncpy(line_text, section_of(inf(&fs), "Inst"), sizeof(line_text) - 1);
        line_text[sizeof(line_text) - 1] = 0;
        for (i = 0; i < 12; ++i) {
            sprintf(tag, "R%02d", i);
            if (!strstr(line_text, tag))
                sprintf(expected + strlen(expected), "HKR,,V%02d,,1" N, i);
        }
        CHECK("W20 the joined section holds exactly the cut sections' lines, in order",
              *expected && !strcmp(joined, expected));
    }
    clear(&fs);
    /* CopyFiles: lists for one folder joined, for two folders reported. */
    for (i = 0; i < 2; ++i) {
        char *p = input + sprintf(input, BASIC "CopyFiles = ");
        int j;
        for (j = 0; j < 12; ++j)
            p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
        p += sprintf(p, N "[DestinationDirs]" N "DefaultDestDir = 12" N);
        if (i)
            p += sprintf(p, "List11_xxxxxxxxxxxxxxx = 11" N);
        for (j = 0; j < 12; ++j)
            p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        for (j = 0; j < 12; ++j) {
            char path[32];
            sprintf(path, "/in/f%02d.dat", j);
            string_file(&fs, path, "file");
        }
        target(&fs, "w98se", "x86");
        if (i)
            CHECK("W20 a long CopyFiles line naming lists for two folders is reported",
                  strstr(report(&fs), "naming lists for different folders") &&
                  !strstr(inf(&fs), dp_name("Install", ".INFCONV.Copy")));
        else
            CHECK("W20 a long CopyFiles line for one folder joins its lists, files copied",
                  strstr(inf(&fs), dp_name("Install", ".INFCONV.Copy")) &&
                  longest_line(section_of(inf(&fs), "Install")) <= LINE_9X &&
                  find(&fs, "/out/f11.dat"));
        clear(&fs);
    }
}

/* Gate cases for W20's long lines and S5's roles on 98 SE. */
static void long_lines_more_9x(void)
{
    char input[16384], *p, value_text[64] = "";
    const char *install, *dirs, *a, *b;
    int j, i;
    Fs fs;
    /* H1: spaces make the line long as written; it is written within 250. */
    p = input + sprintf(input, BASIC "AddReg     =     ");
    for (j = 0; j < 10; ++j)
        p += sprintf(p, "%sR%02d", j ? "                          ,      " : "", j);
    p += sprintf(p, N);
    for (j = 0; j < 10; ++j)
        p += sprintf(p, "[R%02d]" N "HKR,,V%02d,,1" N, j, j);
    p += sprintf(p, "[Big]" N "HKR,,Long,,\"%0260d\"" N, 0);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    install = section_of(inf(&fs), "Install");
    CHECK("W20 a line long by its spacing is written within 250",
          longest_line(install) <= LINE_9X && strstr(install, "R09"));
    clear(&fs);
    /* H1: a long line W20 cannot shorten is reported from the written INF. */
    setup(&fs);
    {
        char *q = input + sprintf(input, BASIC "AddReg = Big" N "[Big]" N "HKR,,Long,,\"");
        memset(q, 'y', 300);
        strcpy(q + 300, "\"" N);
    }
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    CHECK("W20 a written line over 250 is reported",
          strstr(report(&fs), "W20 written line longer than the 9x setup engine reads"));
    clear(&fs);
    /* H2 and M1: lists mapped to 12, one by DefaultDestDir: joined, and the
     * added list's folder is written as the converter writes 12. */
    p = input + sprintf(input, BASIC "CopyFiles = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N "[DestinationDirs]" N "DefaultDestDir = 12" N);
    for (j = 0; j < 11; ++j)
        p += sprintf(p, "List%02d_xxxxxxxxxxxxxxx = 12" N, j);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    for (j = 0; j < 12; ++j) {
        char path[32];
        sprintf(path, "/in/f%02d.dat", j);
        string_file(&fs, path, "file");
    }
    target(&fs, "w98se", "x86");
    dirs = section_of(inf(&fs), "DestinationDirs");
    a = strstr(dirs, "List00_xxxxxxxxxxxxxxx = ");
    b = strstr(dirs, dp_name("Install", ".INFCONV.Copy"));
    if (a) {
        a += strlen("List00_xxxxxxxxxxxxxxx = ");
        sprintf(value_text, "%.*s", (int)(strcspn(a, "\r") < 60 ? strcspn(a, "\r") : 60), a);
    }
    CHECK("W20 lists for one folder, by name or by default, are joined",
          strstr(inf(&fs), dp_name("Install", ".INFCONV.Copy")) && find(&fs, "/out/f11.dat"));
    CHECK("W20 the joined list's folder is written as the others' (W5/W6)",
          a && b && strstr(b, value_text) && strcspn(b, "\r") > strlen(value_text));
    clear(&fs);
    /* M2: a name with INF syntax takes the hash form; a DestinationDirs key
     * is not taken by an added list. */
    sprintf(input, W9_HEAD "Device = Dev 1,USB\\VID_0001" N "[Dev 1]" N "AddReg = A" N
            "[A]" N "HKR,,A,,1" N W9_SERVICE("Dev 1") W9_TAIL);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    CHECK("W19 a name with a space takes the hash form",
          !strstr(inf(&fs), "Dev 1.INFCONV") &&
          strstr(inf(&fs), header_of(dp_name("Dev 1", ".INFCONV.Reg"))));
    clear(&fs);
    p = input + sprintf(input, BASIC "CopyFiles = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N "[DestinationDirs]" N "%s = 11" N, dp_name("Install", ".INFCONV.Copy"));
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    for (j = 0; j < 12; ++j) {
        char path[32];
        sprintf(path, "/in/f%02d.dat", j);
        string_file(&fs, path, "file");
    }
    target(&fs, "w98se", "x86");
    CHECK("W19 an added list does not take a DestinationDirs key",
          !strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Copy"))) &&
          strstr(inf(&fs), "_2]"));
    clear(&fs);
    /* M3: a long line naming a section the INF does not have is kept. */
    p = input + sprintf(input, BASIC "AddReg = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sReg%02d_xxxxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N);
    for (j = 0; j < 11; ++j)
        p += sprintf(p, "[Reg%02d_xxxxxxxxxxxxxxxxx]" N "HKR,,V%02d,,1" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    CHECK("W20 a long line naming a missing section is kept and reported",
          strstr(section_of(inf(&fs), "Install"), "Reg11_xxxxxxxxxxxxxxxxx") &&
          !strstr(inf(&fs), dp_name("Install", ".INFCONV.Add")) &&
          strstr(report(&fs), "naming a section the INF does not have"));
    clear(&fs);
    /* M4: a section first reached as an install section, then named as a
     * models section by a later entry, is refused. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", "[Version]" N "Signature = \"$Windows NT$\"" N
        "[Manufacturer]" N "A = MA" N "B = Both" N "[MA]" N "Dev1 = Both,USB\\VID_0001" N
        "[Both]" N "Dev2 = Inst2,USB\\VID_0002" N "[Inst2]" N "AddReg = A" N "[A]" N "HKR,,A,,1" N);
    CHECK("S5 an install section named later as a models section is refused",
          target(&fs, "w98se", "x86") == 2 && strstr(fs.console, "also an install section"));
    clear(&fs);
    /* L1: long AddReg and DelReg lines touching one value, with a quoted
     * field, a continuation and an inline comment: each joined section
     * keeps its lines whole and in order. */
    p = input + sprintf(input, BASIC "DelReg = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sDel%02d_xxxxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N "AddReg = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sAdd%02d_xxxxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[Del%02d_xxxxxxxxxxxxxxxxx]" N "HKR,,Same%02d" N, j, j);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[Add%02d_xxxxxxxxxxxxxxxxx]" N "HKR,,Same%02d,,\"a,b\" ; set it" N
                     "HKR,,Next%02d,,\\" N "\"cont\"" N, j, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    install = section_of(inf(&fs), "Install");
    a = strstr(install, "DelReg = ");
    b = strstr(install, "AddReg = ");
    CHECK("W20 long DelReg and AddReg lines are both cut, in their order",
          a && b && a < b && longest_line(install) <= LINE_9X &&
          strstr(a, dp_name("Install", ".INFCONV.Add")) && strstr(b, "_2"));
    for (i = 0, j = 0; j < 12; ++j) {
        char want[64];
        sprintf(want, "HKR,,Same%02d,,\"a,b\"", j);
        if (strstr(inf(&fs), want))
            ++i;
    }
    CHECK("W20 every quoted AddReg value is written once, whole", i == 12);
    {
        /* Each joined section, byte for byte: the cut sections' lines in
         * order, as the converter writes them (comment dropped, the
         * continuation joined). */
        char lines[4096], del_want[4096] = "", add_want[4096] = "", del_got[4096], add_got[4096];
        char tag[16], del_name[40], add_name[48];
        size_t n;
        strcpy(del_name, dp_name("Install", ".INFCONV.Add"));
        sprintf(add_name, "%s_2", del_name);
        strncpy(lines, section_of(inf(&fs), "Install"), sizeof(lines) - 1);
        lines[sizeof(lines) - 1] = 0;
        for (j = 0; j < 12; ++j) {
            sprintf(tag, "Del%02d_", j);
            if (!strstr(lines, tag))
                sprintf(del_want + strlen(del_want), "HKR,,Same%02d" N, j);
            sprintf(tag, "Add%02d_", j);
            if (!strstr(lines, tag))
                sprintf(add_want + strlen(add_want), "HKR,,Same%02d,,\"a,b\"" N "HKR,,Next%02d,,\"cont\"" N, j, j);
        }
        strcpy(del_got, section_of(inf(&fs), del_name));
        strcpy(add_got, section_of(inf(&fs), add_name));
        /* section_of keeps the blank line before the next section. */
        for (n = strlen(del_got); n >= 4 && !strcmp(del_got + n - 4, N N); n -= 2)
            del_got[n - 2] = 0;
        for (n = strlen(add_got); n >= 4 && !strcmp(add_got + n - 4, N N); n -= 2)
            add_got[n - 2] = 0;
        CHECK("W20 the joined DelReg section is exactly the cut sections' lines, in order",
              *del_want && !strcmp(del_got, del_want));
        CHECK("W20 the joined AddReg section is exactly the cut sections' lines, in order",
              *add_want && !strcmp(add_got, add_want));
    }
    clear(&fs);
}

/* W19's added names: an install section named @Install, a DestinationDirs
 * key that W17 writes as an added name, and names kept unresolved in a
 * directive are never taken by an added section. */
static void added_names_9x(void)
{
    char input[16384], *p, want[64];
    const char *dirs;
    int j;
    Fs fs;
    /* @Install with a long CopyFiles line: the joined list is a list. */
    p = input + sprintf(input, "[Version]" N "Signature = \"$Windows NT$\"" N
                        "[Manufacturer]" N "Vendor = Models" N "[Models]" N
                        "Device = @Install,USB\\VID_0001" N "[@Install]" N "CopyFiles = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    for (j = 0; j < 12; ++j) {
        char path[32];
        sprintf(path, "/in/f%02d.dat", j);
        string_file(&fs, path, "file");
    }
    target(&fs, "w98se", "x86");
    sprintf(want, ",%s" N, dp_name("@Install", ".INFCONV.Copy"));
    CHECK("W19 the joined list of @Install is named as a list, not a file",
          !strstr(inf(&fs), "@Install.INFCONV") && strstr(section_of(inf(&fs), "@Install"), want) &&
          find(&fs, "/out/f11.dat"));
    clear(&fs);
    /* DestinationDirs keys written by W17 as the names an added list would
     * take (U+00E1 -> a;
     * the other key is the hash, with no letter to accent): the list takes
     * neither, and keeps the DefaultDestDir folder. */
    p = input + sprintf(input, "\xEF\xBB\xBF" BASIC "CopyFiles = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N "[DestinationDirs]" N "DefaultDestDir = 10" N
                 "Inst\xC3\xA1ll.INFCONV.Copy = 11" N "DP58191116 = 11" N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    for (j = 0; j < 12; ++j) {
        char path[32];
        sprintf(path, "/in/f%02d.dat", j);
        string_file(&fs, path, "file");
    }
    target(&fs, "w98se", "x86");
    dirs = section_of(inf(&fs), "DestinationDirs");
    CHECK("W19 an added list takes no DestinationDirs key as written",
          !strcmp(dp_name("Install", ".INFCONV.Copy"), "DP58191116") &&
          strstr(inf(&fs), "[DP58191116_2]") && !strstr(inf(&fs), "[Install.INFCONV.Copy]") &&
          !strstr(dirs, "DP58191116_2"));
    clear(&fs);
    /* The same with a hash that has a letter: the key is written with
     * U+00C9 for E, and the list takes neither key. */
    p = input + sprintf(input, "\xEF\xBB\xBF" "[Version]" N "Signature = \"$Windows NT$\"" N
                        "[Manufacturer]" N "Vendor = Models" N
                        "[Models]" N "Device = OtherInstall,USB\\VID_0001" N
                        "[OtherInstall]" N "CopyFiles = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N "[DestinationDirs]" N "DefaultDestDir = 10" N
                 "DP98\xC3\x89" "3CFA6 = 11" N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    for (j = 0; j < 12; ++j) {
        char path[32];
        sprintf(path, "/in/f%02d.dat", j);
        string_file(&fs, path, "file");
    }
    target(&fs, "w98se", "x86");
    dirs = section_of(inf(&fs), "DestinationDirs");
    CHECK("W19 the hash-shaped key written with an accent is not taken",
          !strcmp(dp_name("OtherInstall", ".INFCONV.Copy"), "DP98E3CFA6") &&
          strstr(inf(&fs), "[DP98E3CFA6_2]") && !strstr(dirs, "DP98E3CFA6_2"));
    clear(&fs);
    /* DefaultDestDir 13 and a list's own 12 are one folder once W5 and W6
     * have written them: the lists are joined. */
    p = input + sprintf(input, BASIC "CopyFiles = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N "[DestinationDirs]" N "DefaultDestDir = 13" N);
    for (j = 0; j < 11; ++j)
        p += sprintf(p, "List%02d_xxxxxxxxxxxxxxx = 12" N, j);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    for (j = 0; j < 12; ++j) {
        char path[32];
        sprintf(path, "/in/f%02d.dat", j);
        string_file(&fs, path, "file");
    }
    target(&fs, "w98se", "x86");
    CHECK("W20 folders compared as written: 13 and 12 are one folder on 98 SE",
          strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Copy"))) &&
          !strstr(report(&fs), "naming lists for different folders"));
    clear(&fs);
    /* A directive kept with names it does not resolve: an added section
     * takes neither name. */
    p = input + sprintf(input, BASIC "DelReg = Install.INFCONV.Add,%s" N "AddReg = ",
                        dp_name("Install", ".INFCONV.Add"));
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sReg%02d_xxxxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[Reg%02d_xxxxxxxxxxxxxxxxx]" N "HKR,,V%02d,,1" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    sprintf(want, "[%s_2]", dp_name("Install", ".INFCONV.Add"));
    CHECK("W19 an added section takes no name a kept directive leaves unresolved",
          !strstr(inf(&fs), "[Install.INFCONV.Add]") &&
          !strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Add"))) && strstr(inf(&fs), want));
    clear(&fs);
}

/* W19 and W20 decided on what SETUPX reads from the converted INF. */
static void emitted_9x(void)
{
    char input[16384], *p, want[64];
    int i, j;
    Fs fs;
    /* A kept directive naming the added section's name with a no-break
     * space after it (W17 writes a space; SETUPX drops it): taken, so the
     * added section is _2. */
    p = input + sprintf(input, "\xEF\xBB\xBF" BASIC "DelReg = %s\xC2\xA0" N "AddReg = ",
                        dp_name("Install", ".INFCONV.Add"));
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sReg%02d_xxxxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[Reg%02d_xxxxxxxxxxxxxxxxx]" N "HKR,,V%02d,,1" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    sprintf(want, "[%s_2]", dp_name("Install", ".INFCONV.Add"));
    CHECK("W19 a name read past its no-break space is taken",
          !strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Add"))) && strstr(inf(&fs), want));
    clear(&fs);
    /* A DestinationDirs key W17 writes as a list's name (U+00E1 -> a): that
     * list goes to 11, the others to 10, so the line is not joined. */
    p = input + sprintf(input, "\xEF\xBB\xBF" BASIC "CopyFiles = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxa", j ? "," : "", j);
    p += sprintf(p, N "[DestinationDirs]" N "DefaultDestDir = 10" N
                 "List11_xxxxxxxxxxxxxx\xC3\xA1 = 11" N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxa]" N "f%02d.dat" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    for (j = 0; j < 12; ++j) {
        char path[32];
        sprintf(path, "/in/f%02d.dat", j);
        string_file(&fs, path, "file");
    }
    target(&fs, "w98se", "x86");
    CHECK("W20 a key written as a list's name gives that list its folder",
          !strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Copy"))) &&
          strstr(report(&fs), "naming lists for different folders"));
    clear(&fs);
    /* 10,system32\drivers and 10,"system32\drivers" are one folder. */
    p = input + sprintf(input, BASIC "CopyFiles = ");
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N "[DestinationDirs]" N "DefaultDestDir = 10,system32\\drivers" N);
    for (j = 0; j < 11; ++j)
        p += sprintf(p, "List%02d_xxxxxxxxxxxxxxx = 10,\"system32\\drivers\"" N, j);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    for (j = 0; j < 12; ++j) {
        char path[32];
        sprintf(path, "/in/f%02d.dat", j);
        string_file(&fs, path, "file");
    }
    target(&fs, "w98se", "x86");
    CHECK("W20 a quoted and a plain subfolder are one folder",
          strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Copy"))));
    clear(&fs);
    /* A kept directive through a string whose key W17 writes as a (U+00E1):
     * SETUPX resolves %A% against it to the added name, so that is taken. */
    p = input + sprintf(input, "\xEF\xBB\xBF" BASIC "DelReg = %%A%%%s" N "AddReg = ",
                        dp_name("Install", ".INFCONV.Add") + 2);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sReg%02d_xxxxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[Reg%02d_xxxxxxxxxxxxxxxxx]" N "HKR,,V%02d,,1" N, j, j);
    p += sprintf(p, "[Strings]" N "\xC3\xA1 = DP" N);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    sprintf(want, "[%s_2]", dp_name("Install", ".INFCONV.Add"));
    CHECK("W19 a name resolved through a string W17 writes is taken",
          !strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Add"))) && strstr(inf(&fs), want));
    clear(&fs);
    /* An unquoted line ending in a backslash and a no-break space: W17 writes
     * a space, so SETUPX reads the next line as its continuation and the
     * directive names the added name, which is then taken. */
    p = input + sprintf(input, "\xEF\xBB\xBF" BASIC "DelReg = DP\\\xC2\xA0" N "%s" N "AddReg = ",
                        dp_name("Install", ".INFCONV.Add") + 2);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "%sReg%02d_xxxxxxxxxxxxxxxxx", j ? "," : "", j);
    p += sprintf(p, N);
    for (j = 0; j < 12; ++j)
        p += sprintf(p, "[Reg%02d_xxxxxxxxxxxxxxxxx]" N "HKR,,V%02d,,1" N, j, j);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    CHECK("W19 a name read across a continuation W17 makes is taken",
          !strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Add"))) && strstr(inf(&fs), want));
    clear(&fs);
    /* Folders compared as SETUPX reads them: "my folder" and "myfolder" are
     * two (spaces inside a field are kept); "caf" U+00E9 and "cafe" are one
     * once W17 has written them. */
    for (i = 0; i < 2; ++i) {
        p = input + sprintf(input, "%s" BASIC "CopyFiles = ", i ? "\xEF\xBB\xBF" : "");
        for (j = 0; j < 12; ++j)
            p += sprintf(p, "%sList%02d_xxxxxxxxxxxxxxx", j ? "," : "", j);
        p += sprintf(p, N "[DestinationDirs]" N "%s", i ?
                     "DefaultDestDir = 10,caf\xC3\xA9" N "List11_xxxxxxxxxxxxxxx = 10,cafe" N :
                     "DefaultDestDir = 10,my folder" N "List11_xxxxxxxxxxxxxxx = 10,myfolder" N);
        for (j = 0; j < 12; ++j)
            p += sprintf(p, "[List%02d_xxxxxxxxxxxxxxx]" N "f%02d.dat" N, j, j);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        for (j = 0; j < 12; ++j) {
            char path[32];
            sprintf(path, "/in/f%02d.dat", j);
            string_file(&fs, path, "file");
        }
        target(&fs, "w98se", "x86");
        if (i)
            CHECK("W20 folders that W17 writes alike are one folder",
                  strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Copy"))) &&
                  !strstr(report(&fs), "naming lists for different folders") &&
                  longest_line(section_of(inf(&fs), "Install")) <= LINE_9X &&
                  find(&fs, "/out/f11.dat"));
        else
            CHECK("W20 a space inside a folder name is kept: two folders",
                  !strstr(inf(&fs), header_of(dp_name("Install", ".INFCONV.Copy"))) &&
                  strstr(report(&fs), "naming lists for different folders"));
        clear(&fs);
    }
    /* Two short written lines that SETUPX reads as one of 300 characters
     * (the backslash and no-break space W17 makes a continuation). */
    {
        char *q = input + sprintf(input, "\xEF\xBB\xBF" BASIC "AddReg = Big" N "[Big]" N "HKR,,A,,");
        memset(q, 'y', 200);
        q += 200;
        q += sprintf(q, "\\\xC2\xA0" N);
        memset(q, 'z', 100);
        strcpy(q + 100, N);
    }
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    CHECK("W20 a line read across a continuation over 250 is reported",
          longest_line(inf(&fs)) <= LINE_9X &&
          strstr(report(&fs), "W20 written line longer than the 9x setup engine reads "
                 "(250 characters) across a continuation"));
    clear(&fs);
    /* The loader section's reports and lines carry its name, given on the
     * converted INF; no mark is left. */
    sprintf(input, W9_HEAD "Device = Inst,USB\\VID_0001" N "[Inst]" N "AddReg = A.reg" N
            "[A.reg]" N "HKR,,A,,1" N W9_SERVICE("Inst") W9_TAIL);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    {
        char line_want[160], reg_want[160];
        sprintf(line_want, "W9 [Inst] AddReg = A.reg -> AddReg = A.reg,%s | 9x loader registration",
                dp_name("Inst", ".INFCONV.Reg"));
        sprintf(reg_want, "W9 [%s] (added) -> HKR,,DevLoader,,*ntkern",
                dp_name("Inst", ".INFCONV.Reg"));
        CHECK("W9 the loader's reports name the section given on the converted INF",
              strstr(report(&fs), line_want) && strstr(report(&fs), reg_want) &&
              !strstr(report(&fs), "\\xFF") && !strchr(inf(&fs), '\xFF') &&
              strstr(section_of(inf(&fs), dp_name("Inst", ".INFCONV.Reg")), "NTMPDriver,,wdm.sys"));
    }
    clear(&fs);
    /* A DelReg line ending in a backslash and a no-break space: SETUPX reads
     * the AddReg line after it as its continuation, so the loader section
     * would be named under DelReg, not AddReg; the run refuses. */
    sprintf(input, "\xEF\xBB\xBF" W9_HEAD "Device = Inst,USB\\VID_0001" N "[Inst]" N
            "DelReg = Old\\\xC2\xA0" N "AddReg = A.reg" N "[Old]" N "HKR,,B" N
            "[A.reg]" N "HKR,,A,,1" N W9_SERVICE("Inst") W9_TAIL);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/wdm.sys", "image", 5);
    CHECK("W19 an added name read under another key than the conversion wrote is refused",
          target(&fs, "w98se", "x86") == 2 && !find(&fs, "/out/dev.inf") &&
          strstr(fs.console, "W19 an added section's name is missing, repeated or read elsewhere in the converted INF: "));
    clear(&fs);
}

static void large_input(void)
{
    Fs fs;
    char *input = malloc(2000000), *p;
    int i;
    clock_t start;
    double elapsed;
    if (!input)
        abort();
    p = input;
    p += sprintf(p, "%s", BASIC);
    /* A large description and fewer distinct install sections mirror vendor INFs. */
    p += sprintf(p, "[Models]" N);
    for (i = 0; i < 8000; ++i)
        p += sprintf(p, "Device%04d=Install,PCI\\ID_%04d,%0180d" N, i, i, i);
    p += sprintf(p, "[Unused]" N);
    for (i = 0; i < 7000; ++i)
        p += sprintf(p, "; %020d" N, i);
    setup(&fs);
    utf16(&fs, "/in/dev.inf", input);
    free(input);
    start = clock();
    CHECK("large UTF16 INF converts", target(&fs, "xp", "x86") == 0);
    elapsed = (double)(clock() - start) / CLOCKS_PER_SEC;
    CHECK("large INF model count", strstr(report(&fs), "Model lines: 8001" N));
    printf("Large UTF-16 INF: %.3f seconds\n", elapsed);
    clear(&fs);
}

/* S9: an INF of three devices; B and C share an install section. */
#define S9_INF "[Version]" N "Signature = \"$Windows NT$\"" N "Class = Net" N \
    "Provider = %Maker%" N \
    "[Manufacturer]" N "%Maker% = Models" N \
    "[Models]" N "%DescA% = InstA, PCI\\VEN_1&DEV_A" N \
    "%DescB% = InstB, PCI\\VEN_1&DEV_B, PCI\\CC_0280" N \
    "%DescC% = InstB, PCI\\VEN_1&DEV_C" N \
    "[InstA]" N "AddReg = Common, RegA" N "CopyFiles = FilesA" N \
    "[InstB]" N "AddReg = Common, RegB" N "CopyFiles = FilesB" N \
    "[Common]" N "HKR,,Shared,0,%Shared%" N \
    "[RegA]" N "HKR,,OnlyA,0,%OnlyA%" N \
    "[RegB]" N "HKR,,OnlyB,0,%OnlyB%" N \
    "[FilesA]" N "a.dat" N "[FilesB]" N "b.dat" N \
    "[DestinationDirs]" N "DefaultDestDir = 11" N "FilesA = 11,%SubA%" N "FilesB = 11" N \
    "[SourceDisksNames]" N "1 = Disk" N "[SourceDisksFiles]" N "a.dat = 1" N "b.dat = 1" N \
    "[Strings]" N "Maker = \"Maker\"" N "DescA = \"Card A\"" N \
    "DescB = \"%Family% B\"" N "DescC = \"Card C\"" N "Family = \"%Brand% family\"" N \
    "Brand = \"Brand\"" N "Shared = \"shared\"" N "OnlyA = \"only A\"" N \
    "OnlyB = \"only B 100%% sure\"" N "Unused = \"never named\"" N "SubA = \"suba\"" N

static int choose_run(Fs *fs, const char *os, const char *const *extra, size_t n)
{
    const char *args[16] = {"infconvc", "/in", "/os", os, "/arch", "x86", "/out", "/out"};
    size_t i, argc = 8;
    for (i = 0; i < n && argc < COUNT(args); ++i)
        args[argc++] = extra[i];
    return run(fs, NULL, NULL, (int)argc, args);
}

static void s9_package(Fs *fs)
{
    setup(fs);
    string_file(fs, "/in/dev.inf", S9_INF);
    string_file(fs, "/in/a.dat", "a");
    string_file(fs, "/in/b.dat", "b");
}

/* S9: the chosen devices' model lines and what they reach; the shared
 * sections kept, the others' sections, strings and DestinationDirs
 * entries left out. */
static void devices_chosen(void)
{
    const char *by_hardware[] = {"/device:pci\\ven_1&dev_b"};
    const char *by_compatible[] = {"/device", "PCI\\CC_0280"};
    const char *both[] = {"/device:PCI\\VEN_1&DEV_A", "/device:PCI\\VEN_1&DEV_C"};
    const char *inf_text;
    Fs fs;
    size_t i;
    for (i = 0; i < 2; ++i) {
        s9_package(&fs);
        CHECK(i ? "S9 a device chosen by its compatible ID converts" :
                  "S9 a device chosen by its hardware ID, any case, converts",
              choose_run(&fs, "me", i ? by_compatible : by_hardware, i ? 2 : 1) == 0);
        inf_text = inf(&fs);
        CHECK("S9 only the chosen model line is kept",
              strstr(section_of(inf_text, "Models"), "InstB, PCI\\VEN_1&DEV_B") &&
              !strstr(inf_text, "DEV_A") && !strstr(inf_text, "DEV_C"));
        CHECK("S9 the unique sections of the others are left out",
              !strstr(inf_text, "[InstA]") && !strstr(inf_text, "[RegA]") &&
              !strstr(inf_text, "[FilesA]"));
        CHECK("S9 the shared and own sections are kept",
              strstr(inf_text, "[InstB]") && strstr(inf_text, "[Common]") &&
              strstr(inf_text, "[RegB]") && strstr(inf_text, "[FilesB]"));
        CHECK("S9 a string named only by a DestinationDirs row left out is left out",
              !strstr(inf_text, "SubA"));
        CHECK("S9 strings no kept line names are left out",
              !strstr(inf_text, "DescA") && !strstr(inf_text, "OnlyA =") &&
              !strstr(inf_text, "Unused") && !strstr(inf_text, "DescC"));
        CHECK("S9 strings named directly and through kept strings are kept",
              strstr(inf_text, "Maker = ") && strstr(inf_text, "DescB = ") &&
              strstr(inf_text, "Family = ") && strstr(inf_text, "Brand = ") &&
              strstr(inf_text, "Shared = ") && strstr(inf_text, "OnlyB = "));
        CHECK("S9 the DestinationDirs entry of a section not written is left out",
              strstr(section_of(inf_text, "DestinationDirs"), "DefaultDestDir = 11") &&
              strstr(section_of(inf_text, "DestinationDirs"), "FilesB") &&
              !strstr(inf_text, "FilesA"));
        CHECK("S9 the report counts what was left out",
              strstr(report(&fs), "S9 model lines left out, no chosen device ID on them: 2") &&
              strstr(report(&fs), "S9 strings left out, no kept line names them: 5") &&
              strstr(report(&fs), "S9 DestinationDirs entries left out, their sections not written: 1"));
        CHECK("S9 the files of the others are not copied",
              find(&fs, "/out/b.dat") && !find(&fs, "/out/a.dat"));
        clear(&fs);
    }
    s9_package(&fs);
    CHECK("S9 two devices of different install sections", choose_run(&fs, "xp", both, 2) == 0);
    inf_text = inf(&fs);
    CHECK("S9 both chosen lines and their sections kept, the third left out",
          strstr(inf_text, "DEV_A") && strstr(inf_text, "DEV_C") && !strstr(inf_text, "DEV_B") &&
          strstr(inf_text, "[RegA]") && strstr(inf_text, "[RegB]") &&
          strstr(inf_text, "DescC = ") && !strstr(inf_text, "DescB = ") &&
          strstr(inf_text, "SubA = ") &&
          !strstr(inf_text, "Family = "));
    clear(&fs);
    s9_package(&fs);
    CHECK("S9 no device chosen keeps every device and string", choose_run(&fs, "me", NULL, 0) == 0);
    inf_text = inf(&fs);
    CHECK("S9 no device chosen keeps every device and string",
          strstr(inf_text, "DEV_A") && strstr(inf_text, "DEV_C") &&
          strstr(inf_text, "Unused = ") && !strstr(report(&fs), "S9 "));
    clear(&fs);
}

/* S9 on the command line: the listing, a chosen ID on no model line, an
 * empty choice, and the listing's refusal of nothing written. */
/* S9: the window's /model key keeps the one row, not every row with its
 * ID; an INF a kept line includes is written whole, or nothing is. */
static void devices_keys(void)
{
    const char dup[] = "[Version]" N "Signature = \"$Windows NT$\"" N
        "[Manufacturer]" N "V = M" N "[M]" N "One = InstA, USB\\VID_0001" N
        "Two = InstB, USB\\VID_0001" N "Three = InstB, USB\\VID_0002, USB\\VID_0001" N
        "[InstA]" N "AddReg = RegA" N "[InstB]" N "AddReg = RegB" N
        "[RegA]" N "HKR,,A,0,1" N "[RegB]" N "HKR,,B,0,1" N;
    const char main_inf[] = "[Version]" N "Signature = \"$Windows NT$\"" N
        "[Manufacturer]" N "V = M" N "[M]" N "Main = InstM, USB\\VID_0010" N
        "[InstM]" N "Include = helper.inf" N "Needs = Helper.Sec" N;
    const char helper_inf[] = "[Version]" N "Signature = \"$Windows NT$\"" N
        "[Manufacturer]" N "V = H" N "[H]" N "Help = Helper.Sec, USB\\VID_0020" N
        "[Helper.Sec]" N "AddReg = HelpReg" N "[HelpReg]" N "HKR,,H,0,1" N;
    const char helper_bare[] = "[Version]" N "Signature = \"$Windows NT$\"" N
        "[Helper.Sec]" N "AddReg = HelpReg" N "[HelpReg]" N "HKR,,H,0,1" N;
    const char *row[] = {"/model:dev.inf|M|7"};
    const char *by_id[] = {"/device:USB\\VID_0001"};
    const char *main_one[] = {"/device:USB\\VID_0010"};
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", dup);
    CHECK("S9 a /model key converts", choose_run(&fs, "xp", row, 1) == 0);
    CHECK("S9 a /model key keeps its one row only",
          strstr(inf(&fs), "Two = InstB") && !strstr(inf(&fs), "One = ") &&
          !strstr(inf(&fs), "Three = ") && !strstr(inf(&fs), "[RegA]"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", dup);
    CHECK("S9 /device keeps every row carrying the ID",
          choose_run(&fs, "xp", by_id, 1) == 0 && strstr(inf(&fs), "One = ") &&
          strstr(inf(&fs), "Two = ") && strstr(inf(&fs), "Three = "));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/main.inf", main_inf);
    string_file(&fs, "/in/helper.inf", helper_inf);
    CHECK("S9 an included INF with no chosen device converts", choose_run(&fs, "xp", main_one, 1) != 2);
    CHECK("S9 an included INF with no chosen device is written whole",
          strstr(text(&fs, "/out/main.inf"), "Include = helper.inf") &&
          strstr(text(&fs, "/out/helper.inf"), "[Helper.Sec]") &&
          strstr(text(&fs, "/out/helper.inf"), "HKR,,H,0,1") &&
          strstr(report(&fs), "S9 converted whole, as a written INF includes it: helper.inf"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/main.inf", main_inf);
    string_file(&fs, "/in/helper.inf", helper_bare);
    CHECK("S9 an included INF that cannot be written refuses the run",
          choose_run(&fs, "xp", main_one, 1) == 2 &&
          strstr(fs.console, "S9 the included INF helper.inf could not be written") &&
          !find(&fs, "/out/main.inf"));
    clear(&fs);
    {
        /* The section main.inf needs is reached in helper.inf only by a
         * device not chosen, while another device of helper.inf is. */
        const char helper_two[] = "[Version]" N "Signature = \"$Windows NT$\"" N
            "[Manufacturer]" N "V = H" N "[H]" N "Help = Helper.Sec, USB\\VID_0020" N
            "Other = Other.Sec, USB\\VID_0030" N
            "[Helper.Sec]" N "AddReg = HelpReg" N "[HelpReg]" N "HKR,,H,0,1" N
            "[Other.Sec]" N "AddReg = OtherReg" N "[OtherReg]" N "HKR,,O,0,1" N;
        /* helper.inf includes main.inf in turn: a cycle. */
        const char helper_cycle[] = "[Version]" N "Signature = \"$Windows NT$\"" N
            "[Manufacturer]" N "V = H" N "[H]" N "Help = Helper.Sec, USB\\VID_0020" N
            "Other = Other.Sec, USB\\VID_0030" N
            "[Helper.Sec]" N "AddReg = HelpReg" N "[HelpReg]" N "HKR,,H,0,1" N
            "[Other.Sec]" N "Include = main.inf" N "Needs = InstM" N;
        const char *both[] = {"/device:USB\\VID_0010", "/device:USB\\VID_0030"};
        setup(&fs);
        string_file(&fs, "/in/main.inf", main_inf);
        string_file(&fs, "/in/helper.inf", helper_two);
        CHECK("S9 an included INF of which a device was chosen converts",
              choose_run(&fs, "xp", both, 2) != 2);
        CHECK("S9 an included INF of which a device was chosen is written whole",
              strstr(text(&fs, "/out/helper.inf"), "[Helper.Sec]") &&
              strstr(text(&fs, "/out/helper.inf"), "HKR,,H,0,1") &&
              strstr(text(&fs, "/out/helper.inf"), "[Other.Sec]") &&
              strstr(report(&fs), "S9 converted whole, as a written INF includes it: helper.inf"));
        clear(&fs);
        setup(&fs);
        string_file(&fs, "/in/main.inf", main_inf);
        string_file(&fs, "/in/helper.inf", helper_cycle);
        CHECK("S9 an include cycle ends and converts", choose_run(&fs, "xp", both, 2) != 2);
        CHECK("S9 an include cycle writes both INFs whole",
              strstr(text(&fs, "/out/helper.inf"), "[Helper.Sec]") &&
              strstr(text(&fs, "/out/helper.inf"), "[Other.Sec]") &&
              strstr(text(&fs, "/out/main.inf"), "[InstM]") &&
              occurrences(report(&fs), "S9 converted whole, as a written INF includes it: helper.inf") == 1 &&
              occurrences(report(&fs), "S9 converted whole, as a written INF includes it: main.inf") == 1);
        clear(&fs);
    }
    {
        /* A tab inside a listed field is written as a space: every line has
         * seven fields. */
        const char tabbed[] = "[Version]" N "Signature = \"$Windows NT$\"" N
            "[Manufacturer]" N "V = M" N "[M]" N
            "\"Card\tA\" = Inst, \"PCI\\VEN_1&DEV_2\", \"PCI\\CC\t02\"" N
            "Plain = Inst, PCI\\VEN_1&DEV_3" N "[Inst]" N "AddReg = R" N "[R]" N "HKR,,A,0,1" N;
        const char *list[] = {"infconvc", "/in", "/os", "xp", "/devices"};
        setup(&fs);
        string_file(&fs, "/in/dev.inf", tabbed);
        CHECK("S9 /devices with a tab inside a field lists", run(&fs, NULL, NULL, COUNT(list), list) == 0);
        CHECK("S9 a tab inside a listed field is written as a space",
              strstr(fs.console, "dev.inf\tPCI\\VEN_1&DEV_2\tInst\tCard A\tPCI\\CC 02\tM\t6" N) &&
              strstr(fs.console, "dev.inf\tPCI\\VEN_1&DEV_3\tInst\tPlain\t\tM\t7" N) &&
              occurrences(fs.console, "\t") == 12);
        clear(&fs);
    }
    {
        /* A tab inside a models section's name: the listed key, with the
         * tab printed as a space, selects its row. Two [Manufacturer]
         * entries naming one models section list its lines once. */
        const char tab_models[] = "[Version]" N "Signature = \"$Windows NT$\"" N
            "[Manufacturer]" N "V = \"M\tX\"" N "W = \"M\tX\"" N "[M\tX]" N
            "One = Inst, PCI\\VEN_1&DEV_2" N "Two = Inst, PCI\\VEN_1&DEV_3" N
            "[Inst]" N "AddReg = R" N "[R]" N "HKR,,A,0,1" N;
        const char *list[] = {"infconvc", "/in", "/os", "xp", "/devices"};
        const char *row[] = {"/model:dev.inf|M X|8"};
        setup(&fs);
        string_file(&fs, "/in/dev.inf", tab_models);
        CHECK("S9 /devices lists a shared models section once",
              run(&fs, NULL, NULL, COUNT(list), list) == 0 &&
              strstr(fs.console, "dev.inf\tPCI\\VEN_1&DEV_3\tInst\tTwo\t\tM X\t8" N) &&
              occurrences(fs.console, N) == 2);
        clear(&fs);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", tab_models);
        CHECK("S9 a listed key with a tab printed as a space selects its row",
              choose_run(&fs, "xp", row, 1) != 2 && strstr(inf(&fs), "Two = Inst") &&
              !strstr(inf(&fs), "One = Inst"));
        clear(&fs);
    }
}

/* The window's output folder: the default follows the target and
 * bitness until the user picks or types another folder, which is kept. */
static void output_kept(void)
{
    CHECK("Window: an empty output field takes the default", !InfConvKeepOut("", "C:\\d-me-x86"));
    CHECK("Window: the default the window filled in follows the choices",
          !InfConvKeepOut("C:\\d-me-x86", "C:\\d-me-x86"));
    CHECK("Window: a picked or typed output folder is kept",
          InfConvKeepOut("D:\\mine", "C:\\d-me-x86") && InfConvKeepOut("D:\\mine", ""));
}

static void devices_cli(void)
{
    const char *list[] = {"infconvc", "/in", "/os", "me", "/devices"};
    const char *unknown[] = {"/device:PCI\\VEN_1&DEV_F"};
    const char *empty[] = {"/device:"};
    const char *bare[] = {"/device"};
    const char *one_known[] = {"/device:PCI\\VEN_1&DEV_A", "/device:PCI\\VEN_1&DEV_F"};
    const char *help[] = {"infconvc", "/?"};
    Fs fs;
    s9_package(&fs);
    CHECK("S9 /devices lists and exits 0", run(&fs, NULL, NULL, COUNT(list), list) == 0);
    CHECK("S9 /devices prints one tab-separated line per device",
          strstr(fs.console, "dev.inf\tPCI\\VEN_1&DEV_A\tInstA\tCard A\t\tModels\t8" N) &&
          strstr(fs.console, "dev.inf\tPCI\\VEN_1&DEV_B\tInstB\tBrand family B\tPCI\\CC_0280\tModels\t9" N) &&
          strstr(fs.console, "dev.inf\tPCI\\VEN_1&DEV_C\tInstB\tCard C\t\tModels\t10" N) &&
          occurrences(fs.console, N) == 3);
    CHECK("S9 /devices writes nothing", !find(&fs, "/in-me-x86") && !find(&fs, "/out"));
    clear(&fs);
    s9_package(&fs);
    CHECK("S9 a chosen ID on no model line is refused", choose_run(&fs, "me", unknown, 1) == 2 &&
          strstr(fs.console, "S9 no model line for the target carries the chosen ID "
                 "PCI\\VEN_1&DEV_F; nothing is written.") && !find(&fs, "/out/dev.inf"));
    clear(&fs);
    s9_package(&fs);
    CHECK("S9 one chosen ID on no model line refuses the whole run",
          choose_run(&fs, "me", one_known, 2) == 2 && !find(&fs, "/out/dev.inf"));
    clear(&fs);
    {
        const char *dropped[] = {"/device:USB\\VID_0001", "/device:USB\\VID_0002"};
        char input[512];
        setup(&fs);
        sprintf(input, "%s", "[Version]" N "Signature = \"$Windows NT$\"" N
                "[Manufacturer]" N "V = M" N "[M]" N "A = Inst, USB\\VID_0001" N
                "B = Gone, USB\\VID_0002" N "[Inst]" N);
        string_file(&fs, "/in/dev.inf", input);
        CHECK("S9 an ID whose only model line is dropped (no install section) refuses the run",
              choose_run(&fs, "xp", dropped, 2) == 2 &&
              strstr(fs.console, "carries the chosen ID USB\\VID_0002") &&
              !find(&fs, "/out/dev.inf"));
    }
    clear(&fs);
    s9_package(&fs);
    CHECK("S9 an empty /device: is refused", choose_run(&fs, "me", empty, 1) == 2 &&
          strstr(fs.console, "Invalid command line"));
    clear(&fs);
    s9_package(&fs);
    CHECK("S9 /device without an ID is refused", choose_run(&fs, "me", bare, 1) == 2 &&
          strstr(fs.console, "Invalid command line"));
    clear(&fs);
    {
        const char *list_and_one[] = {"infconvc", "/in", "/os", "me", "/devices",
                                      "/device:PCI\\VEN_1&DEV_A"};
        const char *then_switch[] = {"/device", "/quiet"};
        const char *bad_model[] = {"/model:dev.inf|Models"};
        const char *no_model[] = {"/model:dev.inf|Models|11"};
        s9_package(&fs);
        CHECK("S9 /devices with /device is refused",
              run(&fs, NULL, NULL, COUNT(list_and_one), list_and_one) == 2 &&
              strstr(fs.console, "/devices lists every device"));
        clear(&fs);
        s9_package(&fs);
        CHECK("S9 /device followed by a switch is refused",
              choose_run(&fs, "me", then_switch, 2) == 2 && strstr(fs.console, "Invalid command line"));
        clear(&fs);
        s9_package(&fs);
        CHECK("S9 a /model key without a line is refused",
              choose_run(&fs, "me", bad_model, 1) == 2 && strstr(fs.console, "Invalid command line"));
        clear(&fs);
        s9_package(&fs);
        CHECK("S9 a /model key of no model line is refused",
              choose_run(&fs, "me", no_model, 1) == 2 && !find(&fs, "/out/dev.inf"));
        clear(&fs);
    }
    setup(&fs);
    CHECK("S9 /? names /device and /devices", run(&fs, NULL, NULL, COUNT(help), help) == 0 &&
          strstr(fs.console, "[/device:ID]... | /devices"));
    clear(&fs);
}

/* S9: an INF shaped like a wireless package's, 276 devices each with its
 * own install section and registry sections, is over the 9x bounds whole
 * and within them with one device chosen. */
static void devices_large_9x(void)
{
    char *input = malloc(400000), *p, id[64];
    const char *one[] = {id};
    int j;
    Fs fs;
    if (!input)
        abort();
    p = input + sprintf(input, "[Version]" N "Signature = \"$Windows NT$\"" N "Class = Net" N
                        "[Manufacturer]" N "%%Maker%% = Device, NTx86.5.1" N
                        "[Device.NTx86.5.1]" N);
    for (j = 0; j < 276; ++j)
        p += sprintf(p, "%%Desc%03d%% = Install_%03d, PCI\\VEN_8086&DEV_4229&SUBSYS_%04X8086" N,
                     j, j, 0x1000 + j);
    for (j = 0; j < 276; ++j)
        p += sprintf(p, "[Install_%03d]" N "AddReg = Reg_Common, Reg_%03d, Reg_Region_%d" N
                     "CopyFiles = Files" N "[Install_%03d.Services]" N
                     "AddService = Wl, 2, Wl_Service" N
                     "[Reg_%03d]" N "HKR,,Model,0,%%Model%03d%%" N
                     "HKR,,Setting,0x10001,%d" N "HKR,,Other,0x10001,%d" N, j, j, j % 8, j, j, j, j, j);
    for (j = 0; j < 8; ++j)
        p += sprintf(p, "[Reg_Region_%d]" N "HKR,,Region,0x10001,%d" N, j, j);
    p += sprintf(p, "[Reg_Common]" N "HKR,,Common,0,1" N
                 "HKR, Ndi\\Interfaces, LowerRange, 0, \"ethernet\"" N
                 "[Wl_Service]" N "ServiceBinary = %%12%%\\wl.sys" N
                 "[Files]" N "wl.sys" N "[DestinationDirs]" N "Files = 12" N
                 "[SourceDisksNames]" N "1 = Disk" N "[SourceDisksFiles]" N "wl.sys = 1" N
                 "[Strings]" N "Maker = \"Maker\"" N);
    for (j = 0; j < 276; ++j)
        p += sprintf(p, "Desc%03d = \"Wireless network adapter %03d with a long product name\"" N
                     "Model%03d = \"Wireless adapter model %03d, regional variant\"" N, j, j, j, j);
    setup(&fs);
    string_file(&fs, "/in/wl.inf", input);
    string_file(&fs, "/in/wl.sys", "image");
    choose_run(&fs, "me", NULL, 0);
    CHECK("S9 the whole wireless-shaped INF is over the 9x bounds",
          strlen(text(&fs, "/out/wl.inf")) > 61440 &&
          strstr(report(&fs), "W21 INF exceeds the conservative bounds"));
    clear(&fs);
    sprintf(id, "/device:PCI\\VEN_8086&DEV_4229&SUBSYS_%04X8086", 0x1000 + 137);
    setup(&fs);
    string_file(&fs, "/in/wl.inf", input);
    string_file(&fs, "/in/wl.sys", "image");
    CHECK("S9 one device of the wireless-shaped INF converts", choose_run(&fs, "me", one, 1) == 3 &&
          !strstr(fs.console, "W21"));
    CHECK("S9 one device of the wireless-shaped INF is within the 9x bounds",
          strlen(text(&fs, "/out/wl.inf")) < 4096 && !strstr(report(&fs), "W21") &&
          occurrences(text(&fs, "/out/wl.inf"), N "[") < 16 &&
          strstr(text(&fs, "/out/wl.inf"), "[Install_137]") &&
          strstr(text(&fs, "/out/wl.inf"), "[Reg_Region_1]") &&
          !strstr(text(&fs, "/out/wl.inf"), "[Reg_Region_2]") &&
          strstr(text(&fs, "/out/wl.inf"), "Desc137 = ") &&
          !strstr(text(&fs, "/out/wl.inf"), "Desc136") &&
          strstr(text(&fs, "/out/wl.inf"), "HKR,Ndi,DeviceID,,\"PCI\\VEN_8086&DEV_4229&SUBSYS_10898086\""));
    clear(&fs);
    free(input);
}

/* W22: no co-installer and no Windows 2000 property page provider is
 * registered on 95, 98 and Me; NT targets keep both. W9: a LowerRange
 * naming Ethernet among others gets the Ethernet interfaces. */
static void wireless_9x(void)
{
    const char input[] = "[Version]" N "Signature = \"$Windows NT$\"" N "Class = Net" N
        "[Manufacturer]" N "V = M" N "[M]" N "D = I, PCI\\VEN_1&DEV_2" N
        "[I]" N "AddReg = R, Co, Pp" N "[I.Services]" N "AddService = W, 2, S" N
        "[S]" N "ServiceBinary = %12%\\w.sys" N
        "[R]" N "HKR, Ndi\\Interfaces, UpperRange, 0, \"ndis5,wifipro\"" N
        "HKR, Ndi\\Interfaces, LowerRange, 0, \"ethernet,wifimon\"" N
        "[Co]" N "HKR,,CoInstallers32,0x00010000,\"wc.dll,Entry\"" N
        "[Pp]" N "HKR,,EnumPropPages32,0,\"wc.dll,Pages\"" N "HKR,,Kept,0,1" N;
    Fs fs;
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    choose_run(&fs, "me", NULL, 0);
    CHECK("W22 the co-installer and property page provider are not registered on Me",
          !strstr(inf(&fs), "CoInstallers32") && !strstr(inf(&fs), "EnumPropPages32") &&
          strstr(inf(&fs), "HKR,,Kept,0,1") &&
          strstr(report(&fs), "W22 co-installer not registered") &&
          strstr(report(&fs), "W22 property page provider not registered") &&
          strstr(fs.console, "W22 co-installer not registered"));
    CHECK("W16 no registration report for a non-image",
          !strstr(report(&fs), "W16"));
    CHECK("W9 a LowerRange naming Ethernet among others gets the Ethernet interfaces",
          strstr(inf(&fs), "HKR,Ndi\\Interfaces,LowerRange,,ethernet") &&
          strstr(inf(&fs), "HKR,Ndi\\Interfaces,DefUpper,,ndis3") &&
          !strstr(report(&fs), "W9 network medium retained") &&
          strstr(report(&fs), "W9 LowerRange names Ethernet among other interfaces"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    choose_run(&fs, "xp", NULL, 0);
    CHECK("W22 an NT target keeps the co-installer and the property page provider",
          strstr(inf(&fs), "CoInstallers32") && strstr(inf(&fs), "EnumPropPages32") &&
          !strstr(report(&fs), "W22"));
    clear(&fs);
    {
        /* W9: the last write of LowerRange counts; a write not of an HKR
         * string leaves it unknown. */
        static const char *const later[] = {
            "HKR, Ndi\\Interfaces, LowerRange, 0, \"ethernet,wifimon\"" N
            "HKR, Ndi\\Interfaces, LowerRange, 0, \"token\"" N,
            "HKLM, Ndi\\Interfaces, LowerRange, 0, \"ethernet,wifimon\"" N,
            "HKR, Ndi\\Interfaces, LowerRange, 0x10001, 1" N
        };
        char text_inf[1024];
        size_t i;
        for (i = 0; i < COUNT(later); ++i) {
            sprintf(text_inf, "%s%s",
                    "[Version]" N "Signature = \"$Windows NT$\"" N "Class = Net" N
                    "[Manufacturer]" N "V = M" N "[M]" N "D = I, PCI\\VEN_1&DEV_2" N
                    "[I]" N "AddReg = R" N "[I.Services]" N "AddService = W, 2, S" N
                    "[S]" N "ServiceBinary = %12%\\w.sys" N "[R]" N, later[i]);
            setup(&fs);
            string_file(&fs, "/in/dev.inf", text_inf);
            choose_run(&fs, "me", NULL, 0);
            CHECK(i ? "W9 a LowerRange not written as an HKR string is not read as Ethernet" :
                      "W9 the last LowerRange written counts",
                  !strstr(inf(&fs), "HKR,Ndi\\Interfaces,LowerRange,,ethernet") &&
                  strstr(report(&fs), "W9 network medium retained") &&
                  (i ? strstr(report(&fs), "W9 the effective LowerRange cannot be determined") != NULL :
                   !strstr(report(&fs), "W9 the effective LowerRange cannot be determined")));
            clear(&fs);
        }
    }
    {
        /* W9: the AddReg operation flags, in order. ethernet: the Ethernet
         * interfaces are written; unknown: the value cannot be determined. */
        static const struct {
            const char *lines, *name;
            int ethernet, unknown;
        } flagged[] = {
            {"HKR, Ndi\\Interfaces, LowerRange, 0, \"ethernet\"" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x2, \"token\"" N,
             "W9 NOCLOBBER after a written LowerRange keeps it", 1, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0, \"token\"" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x2, \"ethernet\"" N,
             "W9 NOCLOBBER does not replace a written LowerRange", 0, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0x2, \"ethernet\"" N,
             "W9 NOCLOBBER with no earlier write is unknown", 0, 1},
            {"HKR, Ndi\\Interfaces, LowerRange, 0x4" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x2, \"ethernet\"" N,
             "W9 NOCLOBBER after DELVAL writes", 1, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0, \"ethernet\"" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x4" N,
             "W9 DELVAL leaves no LowerRange", 0, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0, \"ethernet\"" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x10" N,
             "W9 KEYONLY writes no value", 1, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0, \"token\"" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x20, \"ethernet\"" N,
             "W9 OVERWRITEONLY replaces a written LowerRange", 1, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0x20, \"ethernet\"" N,
             "W9 OVERWRITEONLY with no earlier write is unknown", 0, 1},
            {"HKR, Ndi\\Interfaces, LowerRange, 0, \"ethernet\"" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x10003, 1" N,
             "W9 a skipped NOCLOBBER DWORD write leaves the string read", 1, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0x10001, 1" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x20, \"ethernet,wifimon\"" N,
             "W9 OVERWRITEONLY after a DWORD write replaces it", 1, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0x10001, 1" N
             "HKR, Ndi\\Interfaces, LowerRange, 0x2, \"ethernet\"" N,
             "W9 NOCLOBBER after a DWORD write leaves it unknown as text", 0, 1},
            {"HKR, Ndi\\Interfaces, LowerRange, 0x10" N,
             "W9 KEYONLY alone leaves the value to the registry, no warning", 0, 0},
            {"HKLM, Ndi\\Interfaces, LowerRange, 0x10" N,
             "W9 an HKLM key-only line alone writes nothing", 0, 0},
            {"HKR, Ndi\\Interfaces, LowerRange, 0, \"ethernet\"" N
             "HKLM, Ndi\\Interfaces, LowerRange, 0x2000" N,
             "W9 an HKLM key-only line after the Ethernet write keeps it", 1, 0},
        };
        char text_inf[1024];
        size_t i;
        for (i = 0; i < COUNT(flagged); ++i) {
            sprintf(text_inf, "%s%s",
                    "[Version]" N "Signature = \"$Windows NT$\"" N "Class = Net" N
                    "[Manufacturer]" N "V = M" N "[M]" N "D = I, PCI\\VEN_1&DEV_2" N
                    "[I]" N "AddReg = R" N "[I.Services]" N "AddService = W, 2, S" N
                    "[S]" N "ServiceBinary = %12%\\w.sys" N "[R]" N, flagged[i].lines);
            setup(&fs);
            string_file(&fs, "/in/dev.inf", text_inf);
            CHECK(flagged[i].name,
                  choose_run(&fs, "me", NULL, 0) != 2 && find(&fs, "/out/dev.inf") &&
                  !strstr(inf(&fs), "HKR,Ndi\\Interfaces,DefUpper,,ndis3") == !flagged[i].ethernet &&
                  !strstr(report(&fs), "W9 the effective LowerRange cannot be determined") ==
                      !flagged[i].unknown);
            clear(&fs);
        }
    }
}

/* W16: an image whose code stores 5 and 1 into adjacent bytes before it
 * calls NdisMRegisterMiniport is reported on 98 SE, Me and 2000. */
static void registration_51(void)
{
    static const unsigned char bytes51[] = {
        0xC6, 0x45, 0xF0, 0x05, 0x90, 0xC6, 0x45, 0xF1, 0x01, 0x8D, 0x45, 0xF0, 0x50,
        0xFF, 0x15, 0x80, 0x10, 0x00, 0x00};
    static const unsigned char word51[] = {
        0x66, 0xC7, 0x44, 0x24, 0x10, 0x05, 0x01, 0x8D, 0x44, 0x24, 0x10, 0x50,
        0xA1, 0x80, 0x10, 0x00, 0x00, 0xFF, 0xD0};
    static const unsigned char bytes50[] = {
        0xC6, 0x45, 0xF0, 0x05, 0xC6, 0x45, 0xF1, 0x00, 0x8D, 0x45, 0xF0, 0x50,
        0xFF, 0x15, 0x80, 0x10, 0x00, 0x00};
    /* 5 and 1 stored to bytes that are not adjacent. */
    static const unsigned char apart[] = {
        0xC6, 0x45, 0xF0, 0x05, 0xC6, 0x45, 0xE0, 0x01, 0x8D, 0x45, 0xF0, 0x50,
        0xFF, 0x15, 0x80, 0x10, 0x00, 0x00};
    /* 5.1, the call, then 5.0 and the call again: a 5.0 retry. */
    static const unsigned char retry[] = {
        0xC6, 0x45, 0xF0, 0x05, 0xC6, 0x45, 0xF1, 0x01, 0x8D, 0x45, 0xF0, 0x50,
        0xFF, 0x15, 0x80, 0x10, 0x00, 0x00,
        0xC6, 0x45, 0xF0, 0x05, 0xC6, 0x45, 0xF1, 0x00, 0x8D, 0x45, 0xF0, 0x50,
        0xFF, 0x15, 0x80, 0x10, 0x00, 0x00};
    static const unsigned char *const code[] = {bytes51, word51, bytes50, apart, retry};
    static const size_t sizes[] = {sizeof(bytes51), sizeof(word51), sizeof(bytes50),
                                   sizeof(apart), sizeof(retry)};
    static const char *const systems[] = {"me", "w98se", "w2k", "xp"};
    const char *const names[] = {"NdisMRegisterMiniport"};
    unsigned char b[1536];
    size_t i, k;
    Fs fs;
    for (i = 0; i < COUNT(code); ++i) {
        for (k = 0; k < COUNT(systems); ++k) {
            int expect = (i < 2 || i == 4) && k < 3;
            image(b, 0, "ndis.sys", names, COUNT(names), 0);
            put32(b + 0x98 + 224 + 36, 0x60000020UL);
            memcpy(b + 0x500, code[i], sizes[i]);
            setup(&fs);
            string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
            item(&fs, "/in/driver.sys", b, sizeof(b));
            target(&fs, systems[k], "x86");
            CHECK(expect ? (i == 4 ? "W16 a 5.1 call followed by a 5.0 retry is still reported as possible" :
                            i ? "W16 a word store of 5.1 before the call is reported" :
                                "W16 byte stores of 5 and 1 before the call are reported") :
                           i == 2 ? "W16 a 5.0 registration is not reported" :
                           i == 3 ? "W16 stores to bytes not adjacent are not reported" :
                                    "W16 the registration is not reported on XP",
                  !strstr(report(&fs), "W16 possible NDIS 5.1 registration") == !expect &&
                  (!expect || strstr(report(&fs),
                                     "W16 if the adapter does not start: HOSTCTL ndis51 adopt")) &&
                  !strstr(report(&fs), "W16 adoption:"));
            clear(&fs);
        }
    }
}

static void ndis51_override_imports(void)
{
    static const char *const names[] = {
        "NdisMRegisterMiniport", "NdisMRegisterUnloadHandler", "NdisIMCopySendPerPacketInfo",
        "NdisInitializeString", "NdisMSetTimer"
    };
    static const char *const systems[] = {"w98", "w98se"};
    unsigned char b[1536];
    char line[160];
    size_t i, k;
    Fs fs;

    image(b, 0, "ndis.sys", names, COUNT(names), 0);
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        CHECK("NDIS import check exit code", target(&fs, systems[i], "x86") == (i == 0 ? 1 : 3));
        for (k = 1; k < COUNT(names) - (i == 0); ++k) {
            const char *option = i == 0 ? "NDIS 5.0 stub" : "NDIS 5.1 adopt step";
            sprintf(line, "I8 WinWDM option: ndis.sys!%s | %s" N, names[k], option);
            CHECK(line, strstr(report(&fs), line));
            sprintf(line, "I8 WinWDM option required: ndis.sys!%s" N, names[k]);
            CHECK(line, strstr(report(&fs), line));
        }
        if (i == 0) {
            /* The FE NDIS catalog turns an empty cell into a missing import. */
            CHECK("98 FE reports NdisMSetTimer without an option",
                  strstr(report(&fs), "I8 missing: ndis.sys!NdisMSetTimer" N) &&
                  !strstr(report(&fs), "I8 WinWDM option: ndis.sys!NdisMSetTimer"));
        } else {
            CHECK("98 SE override imports are available", !strstr(report(&fs), "Missing functions:"));
            CHECK("98 SE override imports report adoption",
                  strstr(report(&fs), "W16 adoption:") && strstr(fs.console, "W16 adoption:"));
        }
        clear(&fs);
    }
}

#define NET_MODELS "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N \
    "[Manufacturer]" N "Vendor=Models,NTx86.6.0" N "[Models.NTx86.6.0]" N
#define NET_DRIVER NET_MODELS "Device=Install,PCI\\VEN_0001" N \
    "[Install.NT]" N
#define ROUTE_B_HOOK "HKR,Ndi,NdiInstaller,,\"WKN6ADPT.DLL,WkN6AdoptNdi\"" N
#define ROUTE_B_SHA "HKR,Ndi,WkN6Adopt,,\""

static void adoption_fixture(Fs *fs, const char *leaf, const char *extra,
                             const unsigned char *bytes, size_t length)
{
    char source[2048];
    setup(fs);
    sprintf(source, NET_DRIVER "CopyFiles=Files" N "%s"
            "[Install.NT.Services]" N "AddService=NetSvc,2,Service" N
            "[Service]" N "ServiceBinary=\"%%12%%\\%s\"" N
            "[Files]" N "\"%s\",payload.sys" N
            "[DestinationDirs]" N "Files=12" N, extra, leaf, leaf);
    string_file(fs, "/in/dev.inf", source);
    item(fs, "/in/payload.sys", bytes, length);
}

static void adoption_digest(const unsigned char *image_bytes, size_t size, char *line)
{
    unsigned char digest[32];
    size_t i;
    WkSha256(image_bytes, size, digest);
    strcpy(line, ROUTE_B_SHA);
    for (i = 0; i < sizeof(digest); ++i)
        sprintf(line + strlen(line), "%02x", (unsigned)digest[i]);
    strcat(line, "\"" N);
}

static const char *adoption_reg(const char *converted, const char *install)
{
    const char *addreg = strstr(section_of(converted, install), "AddReg = ");
    char section[32];
    return addreg && sscanf(addreg, "AddReg = %31s", section) == 1 ?
           section_of(converted, section) : "";
}

static void ndis6_setupx_limits(void)
{
    static const char *const refusals[] = {
        "NDIS 6 converted INF exceeds the SETUPX line or section name limit.",
        "NDIS 6 converted INF exceeds the SETUPX package limits."
    };
    static const char advice[] =
        " Choose fewer devices (pick them in the device list of RDC INF Converter, "
        "or use /device: or /model: with INFCONVC) and convert again." N;
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    unsigned char binary[1536];
    char *input = malloc(65536), *p, expected[256];
    size_t i;
    int j;
    Fs fs;

    if (!input)
        abort();
    image(binary, 0, "ndis.sys", modern, COUNT(modern), 0);
    for (i = 0; i < COUNT(refusals); ++i) {
        p = input + sprintf(input, "%s", NET_DRIVER "AddReg=Limits" N "CopyFiles=Files" N
                           "[Install.NT.Services]" N "AddService=NetSvc,2,Service" N
                           "[Service]" N "ServiceBinary=%12%\\vendor.sys" N
                           "[Files]" N "vendor.sys" N "[DestinationDirs]" N "Files=12" N
                           "[Limits]" N);
        if (i)
            for (j = 0; j < 5200; ++j)
                p += sprintf(p, "HKR,,A" N);
        else
            sprintf(p, "HKR,,A,,%0260d" N, 0);
        sprintf(expected, "%s%s", refusals[i], advice);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        item(&fs, "/in/vendor.sys", binary, sizeof(binary));
        CHECK(refusals[i], target(&fs, "w98se", "x86") == 2 &&
              strstr(fs.console, expected) && !find(&fs, "/out/dev.inf"));
        clear(&fs);
    }
    free(input);
}

static void virtual_wifi_9x(void)
{
    static const char *const systems[] = {"w98se", "me", "w95"};
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    static const char input[] =
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N
        "[Manufacturer]" N "Maker=Models,NTx86.6.1" N
        "[Models.NTx86.6.1]" N "Device=Install,USB\\VID_1234&PID_5678" N
        "[Install.NT]" N "CopyFiles=Radio.CopyFiles" N
        "Include=netvwifibus.inf" N "Needs=VWiFiBus.CopyFiles" N
        "[Install.NT.Services]" N "AddService=Radio,2,Radio.Service" N
        "Include=netvwifibus.inf" N "Needs=VWiFiBus.Services" N
        "[Install.NT.HW]" N
        "Include=netvwifibus.inf" N "Needs=VWiFiBus.PnPFilterRegistration" N
        "[Radio.Service]" N "ServiceType=1" N "StartType=3" N "ErrorControl=1" N
        "ServiceBinary=%12%\\rtwlanu.sys" N
        "[Radio.CopyFiles]" N "rtwlanu.sys" N
        "[DestinationDirs]" N "Radio.CopyFiles=12" N
        "[SourceDisksFiles]" N "rtwlanu.sys=1" N
        "[SourceDisksNames]" N "1=Disk" N;
    unsigned char binary[1536];
    const char *written;
    size_t i;
    Fs fs;

    image(binary, 0, "ndis.sys", modern, COUNT(modern), 0);
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        item(&fs, "/in/rtwlanu.sys", binary, sizeof(binary));
        CHECK(systems[i], target(&fs, systems[i], "x86") != 2);
        CHECK("W7 resolves the NDIS 6 image without Virtual Wi-Fi",
              !strstr(fs.console, "cannot resolve") && find(&fs, "/out/rtwlanu.sys"));
        written = inf(&fs);
        CHECK("W7 drops the Virtual Wi-Fi Include and Needs",
              *written && !strstr(written, "netvwifibus.inf") && !strstr(written, "VWiFiBus."));
        CHECK("W7 reports the dropped system INF sections",
              strstr(report(&fs), "system INF sections on target"));
        clear(&fs);
    }
}

static void adoption_9x(void)
{
    static const char *const systems[] = {"w98se", "me", "w95", "w98", "w2k"};
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    static const char *const legacy[] = {"NdisMRegisterMiniport"};
    static const char *const mixed[] = {"NdisMRegisterMiniportDriver", "NdisMRegisterMiniport"};
    static const char *const ordinal[] = {"NdisMRegisterMiniportDriver", "#17"};
    static const char *const unsupported[] = {"NdisMRegisterMiniportDriver", "NdisUnknownApi"};
    static const char *const chosen[] = {"/device:PCI\\VEN_0002"};
    static const char *const variants[] = {
        "legacy", "mixed", "ordinal", "delay", "wrong architecture", "malformed", "wrong module"
    };
    static const char *const collisions[] = {
        "AddReg=Vendor" N "[Vendor]" N "HKR,\"nDI\",\"NdiInstaller\",,other.dll" N,
        "Needs=Shared" N "[Shared]" N "AddReg=Vendor" N "[Vendor]" N
            "HKR,Ndi,WkN6Adopt,,oldhash" N,
        "DelReg=Vendor" N "[Vendor]" N "HKR,Ndi" N,
        "AddReg=Vendor" N "[Vendor]" N "HKR,,NTMPDriver,,other.sys" N,
        "CopyFiles=Extra" N "[Extra]" N "WKN6ADPT.DLL,other.dll" N
    };
    unsigned char b[1536], second[1536];
    char hash[100], hash2[100], leaf[260];
    const char *converted;
    size_t i;
    Fs fs;

    image(b, 0, "NDIS.SYS", modern, COUNT(modern), 0);
    adoption_digest(b, sizeof(b), hash);
    for (i = 0; i < COUNT(systems); ++i) {
        adoption_fixture(&fs, "Renamed.sys", "", b, sizeof(b));
        CHECK(systems[i], target(&fs, systems[i], "x86") != 2);
        converted = inf(&fs);
        CHECK("NDIS 6 per-target hook", occurrences(converted, ROUTE_B_HOOK) == (i < 2) &&
              occurrences(converted, hash) == (i < 2) &&
              occurrences(converted, "WKN6ADPT.DLL") == (i < 2));
        if (i < 3) {
            CHECK("NDIS 6 registration reached by the selected install",
                  strstr(adoption_reg(converted, "Install"),
                         i < 2 ? ROUTE_B_HOOK : "HKR,,DevLoader,,*WDMKIT" N) &&
                  strstr(converted, i < 2 ? "HKR,,DeviceVxDs,,Renamed.sys" N :
                                           "HKR,,NTMPDriver,,Renamed.sys" N));
            CHECK("NDIS 6 selected image copied unchanged",
                  find(&fs, "/out/payload.sys") &&
                  !memcmp(find(&fs, "/out/payload.sys")->data, b, sizeof(b)) &&
                  !find(&fs, "/out/WKN6ADPT.DLL"));
        }
        CHECK("NDIS 6 does not suggest NDIS 5.1 adoption", !strstr(report(&fs), "ndis51 adopt"));
        clear(&fs);
    }

    for (i = 0; i < COUNT(variants); ++i) {
        image(second, i == 4, i == 6 ? "other.sys" : "ndis.sys",
              i == 0 ? legacy : i == 1 ? mixed : i == 2 ? ordinal : modern,
              i == 1 || i == 2 ? 2 : 1, 0);
        if (i == 3) {
            put32(second + 0x98 + 96 + 13 * 8, 0x1200);
            put32(second + 0x98 + 96 + 13 * 8 + 4, 32);
            second[0x400] = 1;
        }
        if (i == 5)
            put32(second + 0x98 + 96 + 12, 20); /* Missing terminator. */
        adoption_fixture(&fs, "legacy.sys", "", second, sizeof(second));
        CHECK(variants[i], target(&fs, "me", "x86") != 2 &&
              !strstr(inf(&fs), "NdiInstaller") && !strstr(inf(&fs), "WkN6Adopt") &&
              strstr(inf(&fs), "HKR,,DeviceVxDs,,legacy.sys" N));
        clear(&fs);
        adoption_fixture(&fs, "legacy.sys", "", second, sizeof(second));
        if (i > 0 && i < 6) {
            CHECK("Windows 95 refuses a rejected NDIS 6 image",
                  target(&fs, "w95", "x86") == 2 && !find(&fs, "/out/dev.inf"));
        } else {
            CHECK("Windows 95 preserves the ordinary W9a route",
                  target(&fs, "w95", "x86") != 2 &&
                  strstr(inf(&fs), "HKR,,NTMPDriver,,legacy.sys" N));
        }
        clear(&fs);
    }

    for (i = 0; i < COUNT(collisions); ++i) {
        adoption_fixture(&fs, "vendor.sys", collisions[i], b, sizeof(b));
        CHECK("NDIS 6 refuses shadowing install entries",
              target(&fs, "w98se", "x86") == 2 && !find(&fs, "/out/dev.inf") &&
              strstr(fs.console, "conflict"));
        clear(&fs);
    }
    adoption_fixture(&fs, "vendor.sys", collisions[3], b, sizeof(b));
    CHECK("NDIS 6 refuses a second Windows 95 loader binding",
          target(&fs, "w95", "x86") == 2 && strstr(fs.console, "conflict"));
    clear(&fs);
    adoption_fixture(&fs, "vendor.sys", "CopyFiles=Extra" N "[Extra]" N
                     "vendor.sys,other.sys" N, b, sizeof(b));
    CHECK("NDIS 6 refuses an ambiguous copy even when the other source is missing",
          target(&fs, "me", "x86") == 2 && strstr(fs.console, "one service image"));
    clear(&fs);

    image(second, 0, "ndis.sys", unsupported, COUNT(unsupported), 0);
    adoption_fixture(&fs, "vendor.sys", "", second, sizeof(second));
    CHECK("NDIS 6 Route B checks accompanying NDIS imports",
          target(&fs, "me", "x86") == 2 && strstr(fs.console, "PE import"));
    clear(&fs);
    {
        /* Record 0119, section 4.3: the NDIS 5.1 alignment pair Realtek's
         * rt86win7.sys imports is the layer's own on the 98 family. */
        static const char *const aligned[] = {
            "NdisMRegisterMiniportDriver", "NdisGetSharedDataAlignment", "NdisMGetDmaAlignment"
        };
        image(second, 0, "ndis.sys", aligned, COUNT(aligned), 0);
        adoption_fixture(&fs, "vendor.sys", "", second, sizeof(second));
        CHECK("Route B takes the NDIS 5.1 alignment pair on 98 SE",
              target(&fs, "w98se", "x86") != 2 && occurrences(inf(&fs), ROUTE_B_HOOK) == 1);
        clear(&fs);
    }

    {
        static const char *const instanceName[] = {
            "NdisMRegisterMiniportDriver", "NdisMQueryAdapterInstanceName"
        };
        const char *const targets[] = { "w98se", "me" };
        image(second, 0, "ndis.sys", instanceName, COUNT(instanceName), 0);
        for (i = 0; i < COUNT(targets); ++i) {
            adoption_fixture(&fs, "e1q6032.sys", "", second, sizeof(second));
            CHECK("Route B accepts the instance name import",
                  target(&fs, targets[i], "x86") != 2 && occurrences(inf(&fs), ROUTE_B_HOOK) == 1);
            CHECK("Route B reports the instance name as supplied",
                  strstr(report(&fs), "I8 WinWDM option: ndis.sys!NdisMQueryAdapterInstanceName | ") &&
                  !strstr(report(&fs), "I8 missing: ndis.sys!NdisMQueryAdapterInstanceName"));
            clear(&fs);
        }
    }

    /* W23: every installed SYS leaf reaches the 9x loader values by its
     * 8.3 name, so a quoted, spaced or long leaf is installed so. */
    adoption_fixture(&fs, "vendor, quoted.sys", "", b, sizeof(b));
    CHECK("Windows 95 installs a quoted SYS leaf by its 8.3 name",
          target(&fs, "w95", "x86") != 2 &&
          strstr(inf(&fs), "HKR,,NTMPDriver,,VENDORQU.SYS" N) &&
          strstr(inf(&fs), "VENDORQU.SYS,payload.sys" N));
    clear(&fs);
    adoption_fixture(&fs, "vendor name.sys", "", b, sizeof(b));
    CHECK("Route B installs a spaced SYS leaf by its 8.3 name",
          target(&fs, "me", "x86") != 2 && strstr(inf(&fs), hash) &&
          strstr(inf(&fs), "HKR,,DeviceVxDs,,VENDORNA.SYS" N));
    clear(&fs);
    adoption_fixture(&fs, "WK6R0001.SYS", "", b, sizeof(b));
    CHECK("Route B refuses a leaf outside the transaction's accepted syntax",
          target(&fs, "me", "x86") == 2 && strstr(fs.console, "limits"));
    clear(&fs);
    memset(leaf, 'a', 110);
    strcpy(leaf + 110, ".sys");
    adoption_fixture(&fs, leaf, "", b, sizeof(b));
    CHECK("Route B accepts a long installed SYS leaf by its 8.3 name",
          target(&fs, "me", "x86") != 2 && strstr(inf(&fs), hash) &&
          strstr(inf(&fs), "HKR,,DeviceVxDs,,AAAAAAAA.SYS" N));
    clear(&fs);
    adoption_fixture(&fs, leaf, "", b, sizeof(b));
    CHECK("Windows 95 installs a leaf beyond its loader buffer by its 8.3 name",
          target(&fs, "w95", "x86") != 2 && strstr(inf(&fs), "HKR,,NTMPDriver,,AAAAAAAA.SYS" N));
    clear(&fs);
    memset(leaf, 'a', 234);
    strcpy(leaf + 234, ".sys");
    adoption_fixture(&fs, leaf, "", b, sizeof(b));
    CHECK("Route B keeps a leaf beyond the SETUPX line limit within it by its 8.3 name",
          target(&fs, "me", "x86") != 2 && strstr(inf(&fs), "HKR,,DeviceVxDs,,AAAAAAAA.SYS" N));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", NET_DRIVER
                "CopyFiles=@vendor.sys" N
                "[Install.NT.Services]" N "AddService=One,2,Service" N
                "AddService=Two,2,Service" N "[Service]" N
                "ServiceBinary=%12%\\vendor.sys" N
                "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/vendor.sys", b, sizeof(b));
    CHECK("NDIS 6 refuses multiple associated services",
          target(&fs, "me", "x86") == 2 && strstr(fs.console, "one service image"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", NET_DRIVER
                "CopyFiles=@vendor.sys" N
                "[Install.NT.Services]" N "AddService=One,2,Service" N
                "[Service]" N "ServiceBinary=%12%\\vendor.sys" N
                "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/vendor.sys", b, sizeof(b));
    CHECK("NDIS 6 recognizes a direct CopyFiles entry",
          target(&fs, "me", "x86") == 3 && strstr(adoption_reg(inf(&fs), "Install"), hash) &&
          strstr(report(&fs), "NdisMRegisterMiniportDriver | NDIS 6 Route B"));
    clear(&fs);

    memcpy(second, b, sizeof(second));
    second[sizeof(second) - 1] = 1;
    adoption_digest(second, sizeof(second), hash2);
    for (i = 0; i < 2; ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", NET_MODELS
                    "DeviceA=A,PCI\\VEN_0001" N "DeviceB=B,PCI\\VEN_0002" N
                    "[A.NT]" N "CopyFiles=FilesA" N
                    "[A.NT.Services]" N "AddService=SvcA,2,Service" N
                    "[B.NT]" N "Needs=B.Copy" N
                    "[B.Copy]" N "CopyFiles=FilesB" N
                    "[B.NT.Services]" N "AddService=SvcB,2,Service" N
                    "[Service]" N "ServiceBinary=%12%\\same.sys" N
                    "[FilesA]" N "same.sys,a.sys" N "[FilesB]" N "same.sys,b.sys" N
                    "[DestinationDirs]" N "DefaultDestDir=13" N);
        item(&fs, "/in/a.sys", b, sizeof(b));
        item(&fs, "/in/b.sys", second, sizeof(second));
        CHECK("NDIS 6 same installed name resolved separately per model",
              (i ? choose_run(&fs, "me", chosen, COUNT(chosen)) :
                   target(&fs, "me", "x86")) != 2 &&
              strstr(adoption_reg(inf(&fs), "B"), hash2) &&
              (i ? !strstr(inf(&fs), hash) :
                   strstr(adoption_reg(inf(&fs), "A"), hash) != NULL));
        CHECK("NDIS 6 model filtering preserves only the required image",
              find(&fs, "/out/b.sys") && (!find(&fs, "/out/a.sys") == !!i));
        clear(&fs);
    }
}

/* W23: the 9x setup engine opens sources by 8.3 names only. The shape of
 * the Windows 7 RTL8157 package that Setup could not finish on 98 SE and Me
 * (rtump62x86.cat, rtump62x86.sys, RtNicProp32.dll). */
static void names_83_9x(void)
{
    static const char *const systems[] = {"w98se", "me", "w95", "w2k", "xp"};
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    unsigned char b[1536];
    const char *converted, *copy;
    char hash[100];
    size_t i;
    Fs fs;

    image(b, 0, "ndis.sys", modern, COUNT(modern), 0);
    adoption_digest(b, sizeof(b), hash);
    for (i = 0; i < COUNT(systems); ++i) {
        int nine = i < 3;
        setup(&fs);
        string_file(&fs, "/in/dev.inf", "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N
                    "CatalogFile=rtump62x86.cat" N
                    "[Manufacturer]" N "Vendor=Models,NTx86.6.0" N "[Models.NTx86.6.0]" N
                    "Device=Install,USB\\VID_0BDA&PID_8157" N
                    "[Install.NT]" N "CopyFiles=Files,Prop" N
                    "[Install.NT.Services]" N "AddService=rtump62x86,2,Service" N
                    "[Service]" N "ServiceBinary=%12%\\rtump62x86.sys" N
                    "[Files]" N "rtump62x86.sys" N
                    "[Prop]" N "RtNicProp32.dll" N "longnam1.dll" N
                    "[DestinationDirs]" N "Files=12" N "Prop=11" N
                    "[SourceDisksNames]" N "1=\"Disk\",,,drv" N
                    "[SourceDisksFiles]" N "rtump62x86.sys=1" N "RtNicProp32.dll=1" N
                    "longnam1.dll=1" N);
        string_file(&fs, "/in/rtump62x86.cat", "catalog");
        item(&fs, "/in/drv/rtump62x86.sys", b, sizeof(b));
        string_file(&fs, "/in/drv/RtNicProp32.dll", "property pages");
        string_file(&fs, "/in/drv/longnam1.dll", "already 8.3");
        CHECK(systems[i], target(&fs, systems[i], "x86") != 2);
        converted = inf(&fs);
        copy = section_of(converted, "Files");
        if (nine) {
            CHECK("W23 the catalog, copy lists and sources by their 8.3 names",
                  strstr(converted, "CatalogFile = RTUMP62X.CAT" N) &&
                  strstr(copy, "RTUMP62X.SYS" N) &&
                  strstr(section_of(converted, "Prop"), "RTNICPRO.DLL" N) &&
                  strstr(section_of(converted, "Prop"), "longnam1.dll" N) &&
                  strstr(section_of(converted, "SourceDisksFiles"), "RTUMP62X.SYS = 1" N) &&
                  strstr(section_of(converted, "SourceDisksFiles"), "RTNICPRO.DLL = 1" N) &&
                  !strstr(converted, "rtump62x86.") && !strstr(converted, "RtNicProp32"));
            CHECK("W23 the files written under their 8.3 names",
                  find(&fs, "/out/RTUMP62X.CAT") && find(&fs, "/out/drv/RTUMP62X.SYS") &&
                  find(&fs, "/out/drv/RTNICPRO.DLL") && find(&fs, "/out/drv/longnam1.dll") &&
                  !memcmp(find(&fs, "/out/drv/RTUMP62X.SYS")->data, b, sizeof(b)) &&
                  !find(&fs, "/out/rtump62x86.cat") && !find(&fs, "/out/drv/rtump62x86.sys") &&
                  !find(&fs, "/out/drv/RtNicProp32.dll"));
            CHECK("W23 reported, the renamed files not reported as skipped",
                  strstr(report(&fs), "W23 8.3 name for the 9x setup engine: rtump62x86.sys -> RTUMP62X.SYS") &&
                  strstr(report(&fs), "W23 8.3 name for the 9x setup engine: RtNicProp32.dll -> RTNICPRO.DLL") &&
                  !strstr(report(&fs), "P6 skipped"));
            CHECK("W23 the 9x loader values name the 8.3 image",
                  strstr(converted, i == 2 ? "HKR,,NTMPDriver,,RTUMP62X.SYS" N :
                                             "HKR,,DeviceVxDs,,RTUMP62X.SYS" N) != NULL);
            if (i < 2)
                CHECK("W23 Route B adopts the image by its 8.3 name", strstr(converted, hash) != NULL);
        } else {
            CHECK("W23 NT targets keep the long names",
                  strstr(converted, "rtump62x86.sys") && strstr(converted, "RtNicProp32.dll") &&
                  find(&fs, "/out/drv/rtump62x86.sys") && !strstr(report(&fs), "W23"));
        }
        clear(&fs);
    }

    /* Two long names of one prefix, an 8.3 name of the package already taken
     * by the first's truncation, and a single-file CopyFiles. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", NET_MODELS "Device=Install,PCI\\VEN_0001" N
                "[Install.NT]" N "CopyFiles=Files,@longname_extra.dll" N
                "[Install.NT.Services]" N "AddService=Svc,2,Service" N
                "[Service]" N "ServiceBinary=%12%\\longname_one.sys" N
                "[Files]" N "longname_one.sys" N "longname_two.sys" N "LONGNAME.SYS" N
                "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/longname_one.sys", b, sizeof(b));
    string_file(&fs, "/in/longname_two.sys", "two");
    string_file(&fs, "/in/LONGNAME.SYS", "taken");
    string_file(&fs, "/in/longname_extra.dll", "extra");
    CHECK("W23 collisions", target(&fs, "me", "x86") != 2);
    converted = inf(&fs);
    CHECK("W23 an 8.3 name of the package is not taken; the next one is numbered",
          strstr(section_of(converted, "Files"), "LONGNAM1.SYS" N) &&
          strstr(section_of(converted, "Files"), "LONGNAM2.SYS" N) &&
          strstr(section_of(converted, "Files"), "LONGNAME.SYS" N) &&
          find(&fs, "/out/LONGNAM1.SYS") && find(&fs, "/out/LONGNAM2.SYS") &&
          find(&fs, "/out/LONGNAME.SYS") &&
          !strcmp((const char *)find(&fs, "/out/LONGNAME.SYS")->data, "taken") &&
          strstr(converted, "HKR,,DeviceVxDs,,LONGNAM1.SYS" N));
    CHECK("W23 a single-file CopyFiles by its 8.3 name",
          strstr(converted, "@LONGNAME.DLL") && find(&fs, "/out/LONGNAME.DLL") &&
          !find(&fs, "/out/longname_extra.dll"));
    clear(&fs);

    /* A file the INF does not name holds the 8.3 name: nothing is written. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", NET_MODELS "Device=Install,PCI\\VEN_0001" N
                "[Install.NT]" N "CopyFiles=Files" N
                "[Install.NT.Services]" N "AddService=Svc,2,Service" N
                "[Service]" N "ServiceBinary=%12%\\longname_one.sys" N
                "[Files]" N "longname_one.sys" N
                "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/longname_one.sys", b, sizeof(b));
    string_file(&fs, "/in/LONGNAME.SYS", "unnamed");
    CHECK("W23 refuses an 8.3 name another file of the package has",
          target(&fs, "me", "x86") == 2 && !find(&fs, "/out/dev.inf") &&
          strstr(fs.console, "W23 8.3 name taken"));
    clear(&fs);
}

/* W23 review cases: compressed sources, cabinet members, DOS device names,
 * files never shipped, and the references the rule reports and leaves. */
static void names_83_review(void)
{
    static const char *const lib[] = {"Helper"};
    unsigned char b[1536];
    const char *converted;
    Fs fs;

    /* Compressed sources keep the form SETUPX looks for. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", NET_MODELS "Device=Install,PCI\\VEN_0001" N
                "[Install.NT]" N "CopyFiles=Files" N
                "[Files]" N "longname_three.sys" N "longname_two.ab" N "longnamefile" N
                "[DestinationDirs]" N "DefaultDestDir=11" N);
    string_file(&fs, "/in/longname_three.sy_", "three");
    string_file(&fs, "/in/longname_two.a_", "two");
    string_file(&fs, "/in/longnamefil_", "none");
    CHECK("W23 compressed sources", target(&fs, "me", "x86") != 2);
    CHECK("W23 a compressed source by the 8.3 name's compressed form",
          find(&fs, "/out/LONGNAME.SY_") && find(&fs, "/out/LONGNAME.AB_") &&
          find(&fs, "/out/LONGNAME._") && !find(&fs, "/out/LONGNAME.A_") &&
          !find(&fs, "/out/LONGNAME"));
    clear(&fs);

    /* A cabinet member keeps its long name. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", NET_MODELS "Device=Install,PCI\\VEN_0001" N
                "[Install.NT]" N "CopyFiles=Files" N
                "[Files]" N "longname_in_cab.sys" N
                "[DestinationDirs]" N "DefaultDestDir=11" N
                "[SourceDisksNames]" N "1=\"Disk\",disk1.cab" N
                "[SourceDisksFiles]" N "longname_in_cab.sys=1" N);
    string_file(&fs, "/in/disk1.cab", "MSCF cabinet");
    CHECK("W23 cabinet", target(&fs, "me", "x86") != 2);
    converted = inf(&fs);
    CHECK("W23 a cabinet member keeps its long name and is reported",
          strstr(section_of(converted, "Files"), "longname_in_cab.sys") &&
          strstr(section_of(converted, "SourceDisksFiles"), "longname_in_cab.sys") &&
          strstr(report(&fs), "W23 cabinet member keeps its long name: longname_in_cab.sys"));
    clear(&fs);

    /* A DOS device name is never given. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", NET_MODELS "Device=Install,PCI\\VEN_0001" N
                "[Install.NT]" N "CopyFiles=Files" N
                "[Files]" N "c on.sys" N
                "[DestinationDirs]" N "DefaultDestDir=11" N);
    string_file(&fs, "/in/c on.sys", "device");
    CHECK("W23 device", target(&fs, "me", "x86") != 2);
    CHECK("W23 a DOS device name is taken", find(&fs, "/out/CON1.SYS") && !find(&fs, "/out/CON.SYS") &&
          strstr(section_of(inf(&fs), "Files"), "CON1.SYS"));
    clear(&fs);

    /* Files never shipped get no name; the references W23 leaves are reported. */
    image(b, 0, "longname_lib.dll", lib, COUNT(lib), 0);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", NET_MODELS "Device=Install,PCI\\VEN_0001" N
                "[Install.NT]" N "CopyFiles=Files,@WdfCoInstaller01009.dll" N "AddReg=Reg" N
                "DelFiles=Old" N
                "[Install.NTamd64]" N "CopyFiles=Wide" N
                "[Files]" N "vendor.sys" N "longname_lib.dll" N
                "[Wide]" N "longname_amd64only.sys" N
                "[Old]" N "longname_lib.dll" N
                "[Reg]" N "HKR,,Helper,0x00010000,\"%11%\\longname_lib.dll\"" N
                "[DestinationDirs]" N "DefaultDestDir=11" N
                "[SourceDisksNames]" N "1=\"Disk\",,,LongFolderName" N
                "[SourceDisksFiles]" N "vendor.sys=1" N "longname_lib.dll=1" N
                "WdfCoInstaller01009.dll=1" N "longname_amd64only.sys=1" N);
    item(&fs, "/in/LongFolderName/vendor.sys", b, sizeof(b));
    string_file(&fs, "/in/LongFolderName/longname_lib.dll", "library");
    string_file(&fs, "/in/LongFolderName/WdfCoInstaller01009.dll", "framework");
    string_file(&fs, "/in/LongFolderName/longname_amd64only.sys", "other");
    CHECK("W23 references", target(&fs, "me", "x86") != 2);
    converted = inf(&fs);
    CHECK("W23 no name for a file the package never ships",
          !strstr(report(&fs), "9x setup engine: WdfCoInstaller01009.dll") &&
          !strstr(report(&fs), "9x setup engine: longname_amd64only.sys") &&
          strstr(section_of(converted, "SourceDisksFiles"), "WdfCoInstaller01009.dll=1") &&
          strstr(section_of(converted, "SourceDisksFiles"), "LONGNAME.DLL"));
    CHECK("W23 reports the references it does not change",
          strstr(report(&fs), "W23 a registry value names a renamed file and is not changed") &&
          strstr(report(&fs), "W23 a DelFiles or RenFiles entry names a renamed file and is not changed") &&
          strstr(report(&fs), "W23 an image imports a renamed file and is not changed: longname_lib.dll!Helper") &&
          strstr(report(&fs), "W23 folder name on a 9x source path is not an 8.3 name and is not changed: LongFolderName"));
    clear(&fs);
}

/* W23: a string value that names a renamed file is given the 8.3 name. */
static void w23_registry(void)
{
    static const char inf_text[] =
        NET_MODELS "Device=Install,PCI\\VEN_0001" N
        "[Install.NT]" N "CopyFiles=Files" N "AddReg=Reg" N
        "[Install.NT.Services]" N "AddService=Svc,2,Service" N
        "[Service]" N "ServiceBinary=%12%\\vendor.sys" N
        "[Files]" N "vendor.sys" N "PHY_REG_PG_T2UB_V1_Enc.txt" N
        "[Reg]" N
        "HKR,,PwrByRateFile,0,\"PHY_REG_PG_T2UB_V1_Enc.txt\"" N
        "HKR,,Lower,0,\"phy_reg_pg_t2ub_v1_enc.TXT\"" N
        "HKR,,Pathed,0x00020000,\"%11%\\PHY_REG_PG_T2UB_V1_Enc.txt\"" N
        "HKR,,Other,0,\"see PHY_REG_PG_T2UB_V1_Enc.txt for more\"" N
        "HKR,,Dir,0,\"PHY_REG_PG_T2UB_V1_Enc.txt\\sub\"" N
        "HKR,,Cmd,0,\"cmd.exe /c C:\\x\\PHY_REG_PG_T2UB_V1_Enc.txt\"" N
        "HKR,,Junk,0x0junk,PHY_REG_PG_T2UB_V1_Enc.txt" N
        "HKR,,Str,0,%PhyFile%" N
        "[Strings]" N "PhyFile=\"PHY_REG_PG_T2UB_V1_Enc.txt\"" N
        "[DestinationDirs]" N "DefaultDestDir=12" N;
    static const char text[] = "x";
    static const char *systems[] = {"w98se", "w2k"};
    unsigned char b[1536];
    Fs fs;
    const char *converted, *reg;
    int i;
    image(b, 0, "vendor.sys", NULL, 0, 0);
    for (i = 0; i < 2; ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", inf_text);
        item(&fs, "/in/vendor.sys", b, sizeof(b));
        string_file(&fs, "/in/PHY_REG_PG_T2UB_V1_Enc.txt", text);
        CHECK("W23 registry run", target(&fs, systems[i], "x86") != 2);
        converted = inf(&fs);
        reg = section_of(converted, "Reg");
        if (!i) {
            CHECK("W23 a value equal to a renamed name is rewritten",
                  strstr(reg, "HKR,,PwrByRateFile,0,\"PHY_REG_.TXT\"") ||
                  strstr(reg, "HKR,,PwrByRateFile,0,PHY_REG_.TXT"));
            CHECK("W23 the match ignores case",
                  strstr(reg, "HKR,,Lower,0,\"PHY_REG_.TXT\"") ||
                  strstr(reg, "HKR,,Lower,0,PHY_REG_.TXT"));
            CHECK("W23 a path has only its last component rewritten",
                  strstr(reg, "%11%\\PHY_REG_.TXT"));
            CHECK("W23 a substring of other text is left alone",
                  strstr(reg, "see PHY_REG_PG_T2UB_V1_Enc.txt for more") &&
                  strstr(reg, "PHY_REG_PG_T2UB_V1_Enc.txt\\sub"));
            CHECK("W23 a command line, malformed flags and a string token are left and reported",
                  strstr(reg, "cmd.exe /c C:\\x\\PHY_REG_PG_T2UB_V1_Enc.txt") &&
                  strstr(reg, "Junk,0x0junk,PHY_REG_PG_T2UB_V1_Enc.txt") &&
                  strstr(reg, "Str,0,%PhyFile%") &&
                  strstr(report(&fs), "W23 a registry value names a renamed file and is not changed: HKR,,Str"));
            CHECK("W23 each rewritten row is reported once, as a change",
                  strstr(report(&fs), "W23 [Reg] HKR,,PwrByRateFile") &&
                  !strstr(strstr(report(&fs), "W23 [Reg] HKR,,PwrByRateFile") + 1,
                          "W23 [Reg] HKR,,PwrByRateFile") &&
                  !strstr(report(&fs), "registry value names a renamed file and is not changed: HKR,,PwrByRateFile"));
        } else {
            CHECK("W23 NT targets keep the registry values",
                  strstr(reg, "PHY_REG_PG_T2UB_V1_Enc.txt") && !strstr(reg, "PHY_REG_.TXT") &&
                  !strstr(report(&fs), "W23"));
        }
        clear(&fs);
    }
}

static const char wkn6_inf[] =
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nCatalogFile=vendor.cat\n"
    "[Manufacturer]\nMaker=Models,NTx86.5.1\n"
    "[Models]\nDevice=Install,PCI\\VEN_1234\n"
    "[Models.NTx86.5.1]\nXP Device=Install,PCI\\VEN_1234\n"
    "[Install.NT]\nCopyFiles=Driver.Copy\nAddReg=Net.Reg\n"
    "Include=netvwifibus.inf,ks.inf\nNeeds=VWiFiBus.CopyFiles,KS.Registration\n"
    "[Install.NT.Services]\nInclude=netvwifibus.inf\nNeeds=VWiFiBus.Services\n"
    "AddService=%Svc%,0x2,Svc.Install\n"
    "[Install.NT.HW]\n"
    "Include=netvwifibus.inf\nNeeds=VWiFiBus.PnPFilterRegistration.HW\n"
    "[Svc.Install]\nServiceType=1\nStartType=0\nErrorControl=1\n"
    "ServiceBinary=%12%\\vendor.sys\nLoadOrderGroup=NDIS\nAddReg=Service.Reg\n"
    "[Service.Reg]\nHKR,Parameters,Other,0,keep\n"
    "HKLM,SYSTEM\\CurrentControlSet\\Services\\InboxSvc\\Parameters,X,0,yes\n"
    "[Net.Reg]\nHKR,Ndi,Service,0,\"%Svc%\"\n"
    "[Install.NT.Wdf]\nKmdfService=%Svc%,Wdf.Install\n"
    "[Wdf.Install]\nKmdfLibraryVersion=1.9\n"
    "[Install.NT.CoInstallers]\nCopyFiles=Wdf.Copy\nAddReg=Wdf.Reg\n"
    "[Wdf.Reg]\nHKR,,CoInstallers32,0x10000,\"WdfCoInstaller01009.dll,WdfCoInstaller\"\n"
    "[Driver.Copy]\nvendor.sys,,,2\n"
    "[Wdf.Copy]\nWdfCoInstaller01009.dll\n"
    "[DestinationDirs]\nDriver.Copy=12\nWdf.Copy=11\nDefaultDestDir=12\n"
    "[SourceDisksFiles.x86]\nvendor.sys=1,drivers\nWdfCoInstaller01009.dll=1\n"
    "[SourceDisksNames]\n1=\"Driver disk\",,,disk\n"
    "[Strings]\nSvc=\"InboxSvc\"\n";

static void wkn6_host(Fs *fs, const char *os, int x64)
{
    fs->system = os;
    fs->x64 = x64;
    fs->driver_result = 1;
    image(fs->loader, x64, NULL, NULL, 0, 0);
}

static int wkn6_convert(Fs *fs, const char *os, const char *arch)
{
    const char *args[] = {"infconvc", "/in", "/os", os, "/arch", arch, "/out", "/out", "/WKN6"};
    return run(fs, NULL, NULL, COUNT(args), args);
}

static int wkn6_run(Fs *fs, const char *os, const char *arch)
{
    wkn6_host(fs, os, !strcmp(arch, "x64"));
    return wkn6_convert(fs, os, arch);
}

static void wkn6_fixture(Fs *fs, const char *from, const char *to, int x64, const char *import)
{
    unsigned char binary[1536];
    const char *names[] = {import};
    char input[sizeof(wkn6_inf) + 512];
    const char *at = from ? strstr(wkn6_inf, from) : NULL;
    setup(fs);
    if (at)
        sprintf(input, "%.*s%s%s", (int)(at - wkn6_inf), wkn6_inf, to, at + strlen(from));
    else
        strcpy(input, wkn6_inf);
    string_file(fs, "/in/dev.inf", input);
    string_file(fs, "/in/vendor.cat", "catalog");
    string_file(fs, "/in/disk/WdfCoInstaller01009.dll", "coinstaller");
    image(binary, x64, "ndis.sys", names, COUNT(names), 0);
    item(fs, "/in/disk/drivers/vendor.sys", binary, sizeof(binary));
}

static int wkn6_loader_from(const char *written, char leaf[13])
{
    static const char binary[] = "ServiceBinary = %12%\\";
    static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUV";
    const char *at = strstr(written, binary);
    if (!at)
        return 0;
    at += sizeof(binary) - 1;
    if (strncmp(at, "W6", 2) || strspn(at + 2, digits) != 6 ||
        strncmp(at + 8, ".SYS\r\n", 6))
        return 0;
    memcpy(leaf, at, 12);
    leaf[12] = 0;
    return 1;
}

static void wkn6_check_loader(Fs *fs, const char *subdir, int direct, char leaf[13])
{
    static const char *const hashes[] = {
        "da960d85c79248ca9d22084fe4d851004453db6bf503f828ddd5f495e4f22e84",
        "3e876bbd24835a4dbe34e051a141d989d50e8ed4673aa66c1d5bfdefeb978c5a"
    };
    const char *written = inf(fs);
    char line[128], path[128];
    int found = wkn6_loader_from(written, leaf);
    CHECK("WKN6 ServiceBinary has an 8.3 loader leaf", found && strlen(leaf) == 12);
    if (!found)
        return;
    sprintf(path, "/out/disk/%s/%s", subdir, leaf);
    same(fs, path, fs->loader, sizeof(fs->loader), "WKN6 package loader bytes");
    sprintf(line, "%s = 1,%s\r\n", leaf, subdir);
    CHECK("WKN6 loader source disk mapping", strstr(written, line));
    sprintf(line, direct ? ",@%s\r\n" : "\r\n%s\r\n", leaf);
    CHECK("WKN6 loader copy entry appears once", occurrences(written, line) == 1);
    sprintf(line, "HKR,Parameters,WkNdis6Loader,0,\"%s\"", leaf);
    CHECK("WKN6 loader leaf in Parameters", strstr(written, line));
    sprintf(line, "HKR,Parameters,WkNdis6LoaderSha256,0,\"%s\"", hashes[fs->x64]);
    CHECK("WKN6 loader SHA-256 in Parameters", strstr(written, line));
    sprintf(line, "WKN6 loader copy: %s", leaf);
    CHECK("WKN6 reports its loader copy", strstr(report(fs), line));
    CHECK("WKN6 Have Disk instruction",
          strstr(report(fs), "WKN6 install: in Device Manager, update the adapter's driver, "
                 "choose Have Disk and select dev.inf"));
    CHECK("WKN6 reads and releases the installed loader once",
          fs->driver_reads == 1 && fs->driver_releases == 1);
}

static void wkn6_loader_copies(void)
{
    Fs fs;
    const char *registration = "NdisMRegisterMiniportDriver";
    char first[13] = "", second[13] = "";
    char line[128];
    wkn6_fixture(&fs, NULL, NULL, 0, registration);
    CHECK("WKN6 first package converted", wkn6_run(&fs, "xp", "x86") != 2);
    wkn6_check_loader(&fs, "drivers", 0, first);
    /* Python hashlib SHA-256 of the fixture service, encoded from its
     * first 30 bits using the base-32 alphabet, gives W6E6P6U6.SYS. */
    CHECK("WKN6 known fixture service and loader name",
          strstr(inf(&fs), "AddService = " WKN6_FIXTURE_SERVICE ",") &&
          !strcmp(first, WKN6_FIXTURE_LOADER));
    clear(&fs);

    wkn6_fixture(&fs, "PCI\\VEN_1234", "PCI\\VEN_4321", 0, registration);
    CHECK("WKN6 second package converted", wkn6_run(&fs, "xp", "x86") != 2);
    wkn6_check_loader(&fs, "drivers", 0, second);
    CHECK("WKN6 different packages have different loader leaves", *first && *second && strcmp(first, second));
    sprintf(line, "/out/disk/drivers/%s", first);
    CHECK("WKN6 second package has only its own loader", !find(&fs, line));
    clear(&fs);
}


static void wkn6_installed_loader(void)
{
    static const struct {
        int present, probe;
        const char *owner, *refusal;
    } cases[] = {
        {1, 1, "OtherService",
         "WKN6 loader copy name is already used by another service on this system: " WKN6_FIXTURE_LOADER},
        {1, 1, WKN6_FIXTURE_SERVICE, NULL},
        {1, 1, NULL, "WKN6 cannot read this system's services: " WKN6_FIXTURE_LOADER},
        {1, 0, "OtherService", NULL},
        {0, 1, "OtherService", NULL},
        {-1, 1, NULL, "WKN6 cannot check this system's loader copy: " WKN6_FIXTURE_LOADER}
    };
    Fs fs;
    size_t i;
    int rc;
    for (i = 0; i < COUNT(cases); ++i) {
        wkn6_fixture(&fs, NULL, NULL, 0, "NdisMRegisterMiniportDriver");
        fs.installed_loader = cases[i].present;
        fs.check_image_user = cases[i].probe;
        fs.image_owner = cases[i].owner;
        rc = wkn6_run(&fs, "xp", "x86");
        if (cases[i].refusal)
            CHECK(cases[i].refusal, rc == 2 && !fs.write_calls && !find(&fs, "/out") &&
                  strstr(fs.console, cases[i].refusal));
        else
            CHECK("WKN6 installed loader allows conversion", rc != 2 &&
                  find(&fs, "/out/disk/drivers/" WKN6_FIXTURE_LOADER));
        CHECK("WKN6 only queries ownership of a present loader",
              fs.image_user_calls == (cases[i].present == 1 && cases[i].probe));
        clear(&fs);
    }
}

static void wkn6_loader_refusals(void)
{
    static const char *const reasons[] = {
        "WKN6 converts on the system the adapter is for",
        "WKN6 needs this system's WKN6.SYS",
        "WKN6 needs this system's WKN6.SYS",
        "WKN6 cannot read this system's WKN6.SYS",
        "WKN6 this system's WKN6.SYS is not an x86 loader",
        "WKN6 reserved package file",
        "WKN6 loader copy name collision"
    };
    Fs fs;
    size_t i;
    for (i = 0; i < COUNT(reasons); ++i) {
        wkn6_fixture(&fs, NULL, NULL, 0, "NdisMRegisterMiniportDriver");
        wkn6_host(&fs, i == 0 ? "w2k" : "xp", 0);
        if (i == 1)
            fs.no_driver = 1;
        if (i == 2 || i == 3)
            fs.driver_result = i == 2 ? 0 : -1;
        if (i == 4)
            image(fs.loader, 1, NULL, NULL, 0, 0);
        if (i == 5)
            string_file(&fs, "/in/w6a01vuf.sYs", "foreign");
        if (i == 6)
            string_file(&fs, "/in/disk/drivers/" WKN6_FIXTURE_LOADER, "foreign");
        CHECK(reasons[i], wkn6_convert(&fs, "xp", "x86") == 2 && !find(&fs, "/out") &&
              strstr(fs.console, reasons[i]));
        CHECK("WKN6 IO releases only successful driver reads",
              fs.driver_reads == (i >= 2) && fs.driver_releases == (i >= 4));
        clear(&fs);
    }
}

static void wkn6_binding(void)
{
    Fs fs;
    const char *targets[] = {"xp", "w2k", "ws03"};
    const char *registration = "NdisMRegisterMiniportDriver";
    const char *name, *end, *written;
    char service[80] = "", line[256], path[256];
    Item *original;
    size_t i;
    static const char *const refused[][2] = {
        {"[Install.NT.Services]", "[Another.Services]"},
        {"[Install.NT]", "[Missing.Install]"},
        {"AddService=%Svc%,0x2,Svc.Install", "AddService=%Svc%,2,Svc.Install\nAddService=Other,2,Svc.Install"},
        {"AddService=%Svc%,0x2,Svc.Install", "AddService=%Svc%,2,Svc.Install\nAddService=InboxSvc,0,Svc.Install"},
        {"[Svc.Install]", "[Svc.Install]\n[Svc.Install]"},
        {"[Svc.Install]", "[Missing.Install]"},
        {"CopyFiles=Driver.Copy", "CopyFiles=Missing.Copy"},
        {"Ndi,Service,0,\"%Svc%\"", "Ndi,Service,0,\"AnotherSvc\""},
        {"vendor.sys,,,2", "vendor.sys,,,2\nvendor.sys,,,2"},
        {"vendor.sys,,,2", "vendor.sys,,,2\nWKN6.SYS"},
        {"vendor.sys,,,2", "vendor.sys,,,2\nw6a01vuf.sYs"},
        {"vendor.sys,,,2", "vendor.sys,,,2\nRDCWKN6_collision.sys"},
        {"vendor.sys,,,2", "vendor.sys,vendor.sys,temp.sys,2"},
        {"vendor.sys=1,drivers", "vendor.sys=1,drivers\nVENDOR.SYS=1,elsewhere"},
        {"vendor.sys=1,drivers", "vendor.sys=1,drivers\n[SourceDisksFiles]\n"
                                 "vendor.sys=1,drivers\nVENDOR.SYS=1,elsewhere"},
        {"Driver.Copy=12", "Driver.Copy=11"},
        {"Other,0,keep", "WkNdis6Image,0,foreign.sys"},
        {"Other,0,keep", "WkNdis6Conversion,0,foreign"},
        {"Other,0,keep", "WkNdis6Event,0,foreign"},
        {"Other,0,keep", "WkNdis6Loader,0,foreign.sys"},
        {"Other,0,keep", "WkNdis6LoaderSha256,0,foreign"},
        {"Parameters,Other,0,keep", ",ImagePath,0,foreign.sys"},
        {"vendor.sys,,,2", "vendor.sys,another.sys,,2"},
        {"%Svc%,Wdf.Install", "%Svc%,Missing.Wdf"},
        {"StartType=0", "StartType=junk"},
        {"StartType=0", "StartType=5"},
        {"AddService=%Svc%,0x2", "AddService=%Svc%,0x100000002"},
        {"vendor.sys,,,2", "vendor.sys,,,junk"},
        {"vendor.sys,,,2", "vendor.sys,,,0x100000002"},
        {"1=\"Driver disk\",,,disk", "1=\"Driver disk\",,,disk\n"
                                    "[SourceDisksNames.x86]\n1=\"Other disk\",,,different"},
        {"1=\"Driver disk\",,,disk", "1=\"Driver disk\",,,disk,0\n"
                                    "[SourceDisksNames.x86]\n1=\"Driver disk\",,,disk,0x10"},
        {"AddReg=Net.Reg", "AddReg=Install.NT.Services,Net.Reg"},
        {"Include=netvwifibus.inf,ks.inf\nNeeds=VWiFiBus.CopyFiles,KS.Registration",
         "Include=netvwifibus.inf\nNeeds=OtherExternal.Install"},
        {"VWiFiBus.CopyFiles", "VWiFiBus.Unknown"},
        {"Ndi,Service,0,\"%Svc%\"", "Ndi,Service,0,\"%Svc%\"\n"
                                    "HKR,,Other,0,\"%12%\\vendor.sys;%12%\\other.sys\""},
        {"Ndi,Service,0,\"%Svc%\"", "Ndi,Service,0,\"%Svc%\"\n"
                                    "HKR,,EventMessageFile,0,\"%12%\\vendor.sys,%12%\\other.sys\""}
    };
    for (i = 0; i < COUNT(targets); ++i) {
        wkn6_fixture(&fs, NULL, NULL, 0, registration);
        CHECK("WKN6 bound package written", wkn6_run(&fs, targets[i], "x86") != 2 && *inf(&fs));
        written = inf(&fs);
        name = strstr(written, "WkNdis6Image,0,\"rdcwkn6_");
        CHECK("WKN6 vendor image binding", name != NULL);
        if (name) {
            name += strlen("WkNdis6Image,0,\"");
            end = strstr(name, ".sys\"");
            CHECK("WKN6 leaf", end && end - name < (int)sizeof(service));
            if (end && end - name < (int)sizeof(service)) {
                if (!i) {
                    memcpy(service, name, (size_t)(end - name));
                    service[end - name] = 0;
                }
                CHECK("WKN6 naming across targets", strlen(service) == (size_t)(end - name) &&
                      !strncmp(service, name, strlen(service)));
                sprintf(line, "AddService = %s,0x2,Svc.Install", service);
                CHECK("WKN6 associated service and flag", strstr(written, line));
                sprintf(line, "AddReg = Service.Reg,%s.Parameters", service);
                CHECK("WKN6 attaches the marks to the associated service install", strstr(written, line));
                sprintf(line, "HKR,Parameters,WkNdis6Conversion,2,\"%s\"", service);
                CHECK("WKN6 marks the associated service", strstr(written, line));
                sprintf(line, "HKR,Ndi,Service,0,\"%s\"", service);
                CHECK("WKN6 Ndi service", strstr(written, line));
                sprintf(line, "KmdfService = %s,Wdf.Install", service);
                CHECK("WKN6 KMDF service", strstr(written, line));
                sprintf(line, "HKLM,SYSTEM\\CurrentControlSet\\Services\\%s\\Parameters,X,0,yes", service);
                CHECK("WKN6 absolute service registry path", strstr(written, line));
                sprintf(line, "%s.sys,,,2", service);
                CHECK("WKN6 copy list and flags", strstr(written, line));
                sprintf(line, "%s.sys = 1,drivers", service);
                CHECK("WKN6 source disk mapping", strstr(written, line));
                sprintf(path, "/out/disk/drivers/%s.sys", service);
                original = find(&fs, "/in/disk/drivers/vendor.sys");
                same(&fs, path, original->data, original->size, "WKN6 vendor bytes");
            }
        }
        CHECK("WKN6 service settings", strstr(written, "ServiceType = 1") && strstr(written, "StartType = 3") &&
              strstr(written, "ServiceBinary = %12%\\" WKN6_FIXTURE_LOADER) &&
              strstr(written, "LoadOrderGroup=NDIS"));
        CHECK("WKN6 does not claim an absent Event Log source", !strstr(written, "WkNdis6Event"));
        CHECK("WKN6 removes just virtual Wi-Fi", strstr(written, "KS.Registration") && strstr(written, "ks.inf") &&
              !strstr(written, "VWiFiBus.") && !strstr(written, "netvwifibus.inf"));
        CHECK("WKN6 keeps KMDF closure", strstr(written, "KmdfLibraryVersion=1.9") && strstr(written, "CoInstallers32") &&
              find(&fs, "/out/disk/WdfCoInstaller01009.dll"));
        CHECK("WKN6 model selection", strstr(written, "[Models]\r\n") &&
              (strstr(written, "XP Device") != NULL) == (i != 1));
        CHECK("WKN6 package omits the original image names", !strstr(written, "WKN6.SYS") &&
              !find(&fs, "/out/WKN6.SYS") && !find(&fs, "/out/disk/drivers/vendor.sys"));
        CHECK("WKN6 signing policy", find(&fs, "/out/vendor.cat") && strstr(report(&fs), "no longer matches"));
        clear(&fs);

        wkn6_fixture(&fs, NULL, NULL, 0, registration);
        CHECK("native conversion stays native", target(&fs, targets[i], "x86") <= 1 &&
              strstr(inf(&fs), "ServiceBinary=%12%\\vendor.sys") &&
              strstr(inf(&fs), "AddService=%Svc%,0x2,Svc.Install") &&
              !strstr(inf(&fs), "WkNdis6Conversion") &&
              strstr(inf(&fs), "VWiFiBus.CopyFiles") && !strstr(inf(&fs), "KmdfService") &&
              find(&fs, "/out/disk/drivers/vendor.sys"));
        clear(&fs);
    }
    for (i = 0; i < COUNT(refused); ++i) {
        wkn6_fixture(&fs, refused[i][0], refused[i][1], 0, registration);
        CHECK(refused[i][1], wkn6_run(&fs, "xp", "x86") == 2 && !find(&fs, "/out"));
        clear(&fs);
    }
    wkn6_fixture(&fs, NULL, NULL, 0, registration);
    if (*service) {
        sprintf(path, "/in/disk/drivers/%s.sys", service);
        string_file(&fs, path, "foreign");
    }
    CHECK("WKN6 refuses existing generated leaf", *service &&
          wkn6_run(&fs, "xp", "x86") == 2 && !find(&fs, "/out"));
    clear(&fs);
    wkn6_fixture(&fs, "CopyFiles=Driver.Copy", "CopyFiles=@vendor.sys", 0, registration);
    CHECK("WKN6 supports a direct vendor copy to DefaultDestDir",
          wkn6_run(&fs, "xp", "x86") != 2 && strstr(inf(&fs), "CopyFiles = @rdcwkn6_"));
    {
        char leaf[13] = "";
        wkn6_check_loader(&fs, "drivers", 1, leaf);
    }
    clear(&fs);
    /* A size in the vendor's SourceDisksFiles row is the vendor image's own. */
    wkn6_fixture(&fs, "vendor.sys=1,drivers", "vendor.sys=1,drivers,12345", 0, registration);
    CHECK("WKN6 converts a sized vendor source row", wkn6_run(&fs, "xp", "x86") != 2);
    {
        char leaf[13] = "";
        wkn6_check_loader(&fs, "drivers", 0, leaf);
        sprintf(line, "%s = 1,drivers,", leaf);
        CHECK("WKN6 loader source row carries no vendor size", *leaf && !strstr(inf(&fs), line) &&
              strstr(inf(&fs), ".sys = 1,drivers,12345"));
    }
    clear(&fs);
    wkn6_fixture(&fs, "Include=netvwifibus.inf,ks.inf\nNeeds=VWiFiBus.CopyFiles,KS.Registration",
                 "Include=other.inf,ks.inf\nNeeds=VWiFiBus.CopyFilesBackup,KS.Registration",
                 0, registration);
    CHECK("WKN6 preserves unrelated similarly named sections",
          wkn6_run(&fs, "xp", "x86") != 2 && strstr(inf(&fs), "Include=other.inf,ks.inf") &&
          strstr(inf(&fs), "Needs=VWiFiBus.CopyFilesBackup,KS.Registration"));
    clear(&fs);
    wkn6_fixture(&fs, "Include=netvwifibus.inf,ks.inf\nNeeds=VWiFiBus.CopyFiles,KS.Registration",
                 "Include=netvwifibus.inf,ks.inf\nNeeds=KS.Registration", 0, registration);
    CHECK("WKN6 drops a virtual Wi-Fi Include even without a paired Needs",
          wkn6_run(&fs, "xp", "x86") != 2 && strstr(inf(&fs), "Include = ks.inf") &&
          !strstr(inf(&fs), "netvwifibus.inf"));
    clear(&fs);
    wkn6_fixture(&fs, "Include=netvwifibus.inf,ks.inf\nNeeds=VWiFiBus.CopyFiles,KS.Registration",
                 "Include=netvwifibus.inf,other.inf\nNeeds=VWiFiBus.CopyFiles,OtherExternal.Install",
                 0, registration);
    CHECK("WKN6 preserves an Include that may supply a retained Needs",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), "Include=netvwifibus.inf,other.inf") &&
          strstr(inf(&fs), "Needs = OtherExternal.Install") &&
          !strstr(inf(&fs), "VWiFiBus.CopyFiles"));
    clear(&fs);
    wkn6_fixture(&fs, "1=\"Driver disk\",,,disk",
                 "1=\"Driver disk\",,,disk\n[SourceDisksNames.x86]\n1=\"Other description\",,,disk",
                 0, registration);
    CHECK("WKN6 allows two descriptions for the same medium", wkn6_run(&fs, "xp", "x86") != 2);
    clear(&fs);
    wkn6_fixture(&fs, "1=\"Driver disk\",,,disk",
                 "1=\"Driver disk\",other.cab,,disk,0x10\n"
                 "[SourceDisksNames.x86]\n1=\"Driver disk\",,,disk", 0, registration);
    CHECK("WKN6 ignores cabinet media on a shadowed disk row",
          wkn6_run(&fs, "xp", "x86") != 2 && *inf(&fs));
    clear(&fs);
    wkn6_fixture(&fs, "1=\"Driver disk\",,,disk",
                 "1=\"Driver disk\",,,disk\n"
                 "[SourceDisksNames.x86]\n1=\"Driver disk\",other.cab,,disk", 0, registration);
    CHECK("WKN6 accepts a missing cabinet tag with a loose vendor image",
          wkn6_run(&fs, "xp", "x86") != 2 && *inf(&fs));
    clear(&fs);
    wkn6_fixture(&fs, "1=\"Driver disk\",,,disk",
                 "1=\"Driver disk\",vendor.cab,,disk,0x10,vendor.tag", 0, registration);
    CHECK("WKN6 rejects forced cabinet media even with a loose vendor image",
          wkn6_run(&fs, "xp", "x86") == 2 && !find(&fs, "/out"));
    clear(&fs);
    wkn6_fixture(&fs, "vendor.sys,,,2", "vendor.sys,,,,2", 0, registration);
    CHECK("WKN6 normalizes a five-field vendor copy with omitted source",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), ".sys,,,2") && !strstr(inf(&fs), ".sys,,,,2"));
    clear(&fs);
    wkn6_fixture(&fs, "AddReg=Service.Reg", "AddReg=,Service.Reg, ; comment", 0, registration);
    CHECK("WKN6 appends the parameter section to parsed AddReg entries",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), "AddReg = Service.Reg,rdcwkn6_"));
    clear(&fs);
    wkn6_fixture(&fs, NULL, NULL, 0, "NdisMRegisterMiniport");
    CHECK("WKN6 needs NDIS 6 import", wkn6_run(&fs, "xp", "x86") == 2 && !find(&fs, "/out"));
    clear(&fs);
    wkn6_fixture(&fs, NULL, NULL, 1, registration);
    CHECK("WKN6 needs PE32 x86", wkn6_run(&fs, "xp", "x86") == 2 && !find(&fs, "/out"));
    clear(&fs);
    wkn6_fixture(&fs, "vendor.sys=1,drivers", "vendor.sys=1,missing", 0, registration);
    CHECK("WKN6 needs vendor media", wkn6_run(&fs, "xp", "x86") == 2 && !find(&fs, "/out"));
    clear(&fs);
    wkn6_fixture(&fs, NULL, NULL, 0, registration);
    CHECK("WKN6 refuses XP x64 without amd64 models", wkn6_run(&fs, "xp", "x64") == 2 && !find(&fs, "/out"));
    CHECK("WKN6 refuses Windows 2000 x64", wkn6_run(&fs, "w2k", "x64") == 2 && !find(&fs, "/out"));
    CHECK("WKN6 refuses Vista x86", wkn6_run(&fs, "vista", "x86") == 2 && !find(&fs, "/out"));
    clear(&fs);
}

/* Intel 4965's shape: the event-log section of every AddService is defined
 * twice. Identical definitions read once; differing ones stay refused. */
static void wkn6_repeated_event(void)
{
    static const char *const targets[] = {"xp", "w2k"};
    static const char head[] =
        "AddService=%Svc%,0x2,Svc.Install,common.EventLog\n"
        "[common.EventLog]\nAddReg=Event.Reg\n";
    static const char reg[] =
        "[Event.Reg]\nHKR,,EventMessageFile,0x00020000,"
        "\"%%SystemRoot%%\\System32\\netevent.dll;%%SystemRoot%%\\System32\\drivers\\VENDOR.SYS\"\n"
        "HKR,,TypesSupported,0x00010001,7";
    char identical[512], differ[512], more[768], service[80], line[160], loader[13];
    const char *registration = "NdisMRegisterMiniportDriver";
    const char *written, *binding;
    Item *original;
    size_t i;
    Fs fs;
    sprintf(identical, "%s[COMMON.EVENTLOG]\naddreg = Event.Reg\n%s", head, reg);
    sprintf(differ, "%s[common.EventLog]\nAddReg=Other.Reg\n%s\n"
            "[Other.Reg]\nHKR,,TypesSupported,0x00010001,7", head, reg);
    for (i = 0; i < COUNT(targets); ++i) {
        wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install", identical, 0, registration);
        CHECK("WKN6 takes an identically repeated event-log section once",
              wkn6_run(&fs, targets[i], "x86") != 2 && find(&fs, "/out/dev.inf"));
        written = inf(&fs);
        CHECK("WKN6 claims the repeated Event Log source once",
              occurrences(written, "HKR,Parameters,WkNdis6Event,0x10003,2") == 1);
        binding = strstr(written, "WkNdis6Image,0,\"rdcwkn6_");
        service[0] = 0;
        if (binding)
            sscanf(binding, "WkNdis6Image,0,\"%79[^.]", service);
        CHECK("WKN6 repeated Event Log has a vendor image binding", *service);
        sprintf(line, "AddService = %s,0x2,Svc.Install,common.EventLog", service);
        CHECK("WKN6 repeated Event Log binds the associated service", strstr(written, line));
        sprintf(line, "/out/disk/drivers/%s.sys", service);
        original = find(&fs, "/in/disk/drivers/vendor.sys");
        same(&fs, line, original->data, original->size, "WKN6 repeated Event Log vendor bytes");
        sprintf(line, "\\System32\\drivers\\%s.sys\"", service);
        CHECK("WKN6 repeated Event Log rewrites the message module", strstr(written, line));
        wkn6_check_loader(&fs, "drivers", 0, loader);
        CHECK("WKN6 writes the repeated event-log section once",
              occurrences(written, "[common.EventLog]") + occurrences(written, "[COMMON.EVENTLOG]") == 1);
        clear(&fs);
        sprintf(more, "%s[common.EventLog]\nAddReg=Event.Reg\n[common.EventLog]\nAddReg=Event.Reg\n%s", head, reg);
        wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install", more, 0, registration);
        CHECK("WKN6 takes three identical definitions once", wkn6_run(&fs, targets[i], "x86") != 2);
        clear(&fs);
        sprintf(more, "%s[common.EventLog]\nAddReg=Event.Reg\n[common.EventLog]\nAddReg=Event.Reg\n"
                "[common.EventLog]\nAddReg=Event.Reg,Other.Reg\n%s\n[Other.Reg]\nHKR,,TypesSupported,0x00010001,7",
                head, reg);
        wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install", more, 0, registration);
        CHECK("WKN6 refuses when only the last of three definitions differs",
              wkn6_run(&fs, targets[i], "x86") == 2 && !find(&fs, "/out"));
        clear(&fs);
        sprintf(more, "%s[common.EventLog]\n[common.EventLog]\nAddReg=Event.Reg\n%s", head, reg);
        wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install", more, 0, registration);
        CHECK("WKN6 refuses an empty first definition against a filled second",
              wkn6_run(&fs, targets[i], "x86") == 2 && !find(&fs, "/out"));
        clear(&fs);
        sprintf(more, "%s[common.EventLog]\n=Event.Reg\n[common.EventLog]\nEvent.Reg\n%s", head, reg);
        wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install", more, 0, registration);
        CHECK("WKN6 refuses a positional row against an explicit empty-key row",
              wkn6_run(&fs, targets[i], "x86") == 2 && !find(&fs, "/out"));
        clear(&fs);
        wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install", differ, 0, registration);
        CHECK("WKN6 refuses a repeated event-log section whose definitions differ",
              wkn6_run(&fs, targets[i], "x86") == 2 && !find(&fs, "/out") &&
              strstr(fs.console, "repeated section in install closure: common.EventLog"));
        clear(&fs);
    }
    sprintf(differ, "%s[COMMON.EVENTLOG]\nAddReg=Event.Reg\n%s\n[common.EventLog]", head, reg);
    wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install", differ, 0, registration);
    CHECK("WKN6 refuses an empty third definition after two matching Event Log definitions",
          wkn6_run(&fs, "xp", "x86") == 2 && !find(&fs, "/out") &&
          strstr(fs.console, "repeated section in install closure: common.EventLog"));
    clear(&fs);
}

static void wkn6_vendor_shapes(void)
{
    static const char input[] =
        "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\n"
        "[Manufacturer]\nVendor=Models,NTx86.6.1\n"
        "[Models.NTx86.6.1]\nDevice=Install.NT,USB\\VID_1234&PID_5678\n"
        "[Install.NT]\nCopyFiles=Driver.Copy\n"
        "[Install.NT.Services]\nAddService=TestSvc,2,Svc.Install,common.EventLog\n"
        "[Svc.Install]\nServiceType=1\nStartType=3\n"
        "ServiceBinary=%12%\\vendor.sys\nLoadOrderGroup=NDIS\n"
        "[common.EventLog]\nAddReg=Event.Reg\n[Event.Reg]\n"
        "HKR,,EventMessageFile,0x00020000,"
        "\"%%SystemRoot%%\\System32\\netevent.dll,%%SystemRoot%%\\System32\\drivers\\media.sys\"\n"
        "[Driver.Copy]\nvendor.sys,media.sys,,,2\n"
        "[DestinationDirs]\nDriver.Copy=12\n"
        "[SourceDisksFiles]\nmedia.sys=1\n[SourceDisksNames]\n1=\"Driver disk\"\n";
    const char *registration = "NdisMRegisterMiniportDriver";
    const char *imports[] = {registration};
    const char *name, *end;
    unsigned char binary[1536];
    char line[256], path[256], auxiliary[sizeof(input) + 128];
    int length;
    Fs fs;

    wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install",
                 "AddService=%Svc%,0x2,Svc.Install,common.EventLog\n"
                 "[common.EventLog]\nAddReg=Event.Reg\n[Event.Reg]\n"
                 "HKR,,EventMessageFile,0x00020000,"
                 "\"%%SystemRoot%%\\System32\\netevent.dll;%%SystemRoot%%\\System32\\drivers\\VENDOR.SYS\"",
                 0, registration);
    CHECK("WKN6 rewrites the Intel event message path",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), "\"%%SystemRoot%%\\System32\\netevent.dll;%%SystemRoot%%\\System32\\drivers\\rdcwkn6_") &&
          strstr(inf(&fs), "HKR,Parameters,WkNdis6Event,0x10003,2") &&
          !strstr(inf(&fs), "VENDOR.SYS"));
    clear(&fs);
    wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install",
                 "AddService=%Svc%,0x2,Svc.Install,common.EventLog\n"
                 "[common.EventLog]\nAddReg=Event.Reg\n[Event.Reg]\n"
                 "HKR,,EventMessageFile,0x00020000,\"%%SystemRoot%%\\System32\\foreign.dll\"",
                 0, registration);
    CHECK("WKN6 does not claim an unrelated Event Log source",
          wkn6_run(&fs, "xp", "x86") != 2 && !strstr(inf(&fs), "WkNdis6Event"));
    clear(&fs);
    wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install",
                 "AddService=%Svc%,0x2,Svc.Install,common.EventLog\n"
                 "[common.EventLog]\nAddReg=Event.Reg\n[Event.Reg]\n"
                 "HKR,,EventMessageFile,0x00020000,"
                 "\"%%SystemRoot%%\\System32\\drivers\\vendor.sys,%%SystemRoot%%\\System32\\foreign.dll\"",
                 0, registration);
    CHECK("WKN6 normalizes a separator after the renamed Event Log module",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), ".sys;%%SystemRoot%%\\System32\\foreign.dll\"") &&
          !strstr(inf(&fs), "WkNdis6Event"));
    clear(&fs);
    wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install",
                 "AddService=%Svc%,0x2,Svc.Install,common.EventLog\n"
                 "[common.EventLog]\nAddReg=Event.Reg\nAddReg=OtherEvent.Reg\n"
                 "[Event.Reg]\nHKR,,EventMessageFile,0x20000,"
                 "\"%%SystemRoot%%\\System32\\drivers\\vendor.sys\"\n"
                 "[OtherEvent.Reg]\nHKR,,EventMessageFile,0x20000,"
                 "\"%%SystemRoot%%\\System32\\foreign.dll\"",
                 0, registration);
    CHECK("WKN6 rewrites the event module without claiming ambiguous AddReg",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), "drivers\\rdcwkn6_") && !strstr(inf(&fs), "WkNdis6Event"));
    clear(&fs);
    wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install",
                 "AddService=%Svc%,0x2,Svc.Install,common.EventLog,Application\n"
                 "[common.EventLog]\nAddReg=Event.Reg\n"
                 "[Event.Reg]\nHKR,,EventMessageFile,0x20000,"
                 "\"%%SystemRoot%%\\System32\\drivers\\vendor.sys\"",
                 0, registration);
    CHECK("WKN6 does not mark an Application Event Log source as a System source",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), "drivers\\rdcwkn6_") && !strstr(inf(&fs), "WkNdis6Event"));
    clear(&fs);
    wkn6_fixture(&fs, "AddService=%Svc%,0x2,Svc.Install",
                 "AddService=%Svc%,0x2,Svc.Install,common.EventLog,System,ExplicitSource\n"
                 "[common.EventLog]\nAddReg=Event.Reg\n"
                 "[Event.Reg]\nHKR,,EventMessageFile,0x20000,"
                 "\"%%SystemRoot%%\\System32\\drivers\\vendor.sys\"",
                 0, registration);
    CHECK("WKN6 does not mark an explicit Event Log source as a same-name source",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), "drivers\\rdcwkn6_") && !strstr(inf(&fs), "WkNdis6Event"));
    clear(&fs);
    wkn6_fixture(&fs, "CopyFiles=Driver.Copy",
                 "CopyFiles=Driver.Copy\nDelReg=RegRemove.delReg\n"
                 "[RegRemove.delReg]\nHKR,NDI\\params\\CountryRegion\nHKR,,SingleBuf",
                 0, registration);
    CHECK("WKN6 keeps the MT7612U registry deletions",
          wkn6_run(&fs, "xp", "x86") != 2 && strstr(inf(&fs), "DelReg=RegRemove.delReg") &&
          strstr(inf(&fs), "[RegRemove.delReg]\r\nHKR,NDI\\params\\CountryRegion\r\nHKR,,SingleBuf"));
    clear(&fs);

    wkn6_fixture(&fs, "CopyFiles=Driver.Copy", "CopyFiles=Driver.Copy\nDelReg=Missing.DelReg",
                 0, registration);
    CHECK("WKN6 refuses missing DelReg section",
          wkn6_run(&fs, "xp", "x86") == 2 && !find(&fs, "/out"));
    clear(&fs);

    name = strstr(input, "[Svc.Install]");
    sprintf(auxiliary, "%.*sAddService=Aux,0,Aux.Install\n"
            "[Aux.Install]\nServiceBinary=%%12%%\\media.sys\n%s",
            (int)(name - input), input, name);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", auxiliary);
    image(binary, 0, "ndis.sys", imports, COUNT(imports), 0);
    item(&fs, "/in/media.sys", binary, sizeof(binary));
    CHECK("WKN6 refuses an auxiliary service using the vendor source leaf",
          wkn6_run(&fs, "xp", "x86") == 2 &&
          strstr(fs.console, "auxiliary service collides") && !find(&fs, "/out"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    image(binary, 0, "ndis.sys", imports, COUNT(imports), 0);
    item(&fs, "/in/media.sys", binary, sizeof(binary));
    CHECK("WKN6 resolves the MT7612U copy source",
          wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), "netevent.dll;%%SystemRoot%%\\System32\\drivers\\rdcwkn6_") &&
          !strstr(inf(&fs), "media.sys") && !find(&fs, "/out/media.sys"));
    name = strstr(inf(&fs), "WkNdis6Image,0,\"rdcwkn6_");
    if (name)
        name += strlen("WkNdis6Image,0,\"");
    end = name ? strchr(name, '"') : NULL;
    CHECK("WKN6 emits a vendor image", end && end - name < 80);
    if (end && end - name < 80) {
        length = (int)(end - name);
        sprintf(line, "%.*s,%.*s,,2\r\n", length, name, length, name);
        CHECK("WKN6 emits both renamed copy fields and the XP flags", strstr(inf(&fs), line));
        sprintf(line, "%.*s = 1", length, name);
        CHECK("WKN6 replaces the actual source mapping", strstr(inf(&fs), line));
        sprintf(path, "/out/%.*s", length, name);
        same(&fs, path, binary, sizeof(binary), "WKN6 aliased vendor bytes");
    }
    clear(&fs);
}

/* Replace the first FROM in BUF (of CAP bytes) with TO; 0 when absent. */
static int replace_once(char *buf, size_t cap, const char *from, const char *to)
{
    char *at = strstr(buf, from);
    size_t tail;
    if (!at || strlen(buf) - strlen(from) + strlen(to) >= cap)
        return 0;
    tail = strlen(at + strlen(from)) + 1;
    memmove(at + strlen(to), at + strlen(from), tail);
    memcpy(at, to, strlen(to));
    return 1;
}

/* The x64 form of the WKN6 fixture: amd64 models and media beside the x86
 * ones, an x64 vendor image under disk/amd64 and an x86 one under
 * disk/drivers, so that the run shows which architecture it took. */
static void wkn6_fixture64(Fs *fs, const char *from, const char *to, int x64, const char *import)
{
    unsigned char binary[1536];
    const char *names[] = {import};
    char input[sizeof(wkn6_inf) + 1024];
    strcpy(input, wkn6_inf);
    CHECK("WKN6 x64 fixture",
          replace_once(input, sizeof(input), "Maker=Models,NTx86.5.1\n",
                       "Maker=Models,NTx86.5.1,NTamd64\n") &&
          replace_once(input, sizeof(input), "[Install.NT]\n",
                       "[Models.NTamd64]\nX64 Device=Install,PCI\\VEN_1234\n[Install.NT]\n") &&
          replace_once(input, sizeof(input), "[SourceDisksNames]\n",
                       "[SourceDisksFiles.amd64]\nvendor.sys=1,amd64\nWdfCoInstaller01009.dll=1\n"
                       "[SourceDisksNames]\n") &&
          (!from || replace_once(input, sizeof(input), from, to)));
    setup(fs);
    string_file(fs, "/in/dev.inf", input);
    string_file(fs, "/in/vendor.cat", "catalog");
    string_file(fs, "/in/disk/WdfCoInstaller01009.dll", "coinstaller");
    image(binary, 0, "ndis.sys", names, COUNT(names), 0);
    item(fs, "/in/disk/drivers/vendor.sys", binary, sizeof(binary));
    image(binary, x64, "ndis.sys", names, COUNT(names), 0);
    item(fs, "/in/disk/amd64/vendor.sys", binary, sizeof(binary));
}

/* The file PATH of the fixture, given new contents. */
static void refill(Fs *fs, const char *path, const void *data, size_t n)
{
    Item *f = find(fs, path);
    if (!f || !(f->data = realloc(f->data, n + 1)))
        abort();
    memcpy(f->data, data, n);
    f->data[n] = 0;
    f->size = n;
}

/* A second import descriptor, ntoskrnl.exe with NAMES, beside image()'s
 * ndis.sys one (descriptors at file 0x200, thunks at 0x2c0, names at 0x480). */
static void module_imports(unsigned char *b, int x64, const char *module,
                           const char *const *names, size_t n);

static void kernel_imports(unsigned char *b, int x64, const char *const *names, size_t n)
{
    module_imports(b, x64, "ntoskrnl.exe", names, n);
}

static void module_imports(unsigned char *b, int x64, const char *module,
                           const char *const *names, size_t n)
{
    unsigned char *dir = b + 0x98 + (x64 ? 112 : 96);
    size_t i, pos = 0x480, width = x64 ? 8 : 4;
    put32(dir + 12, 60);
    put32(b + 0x214 + 12, 0x1060);
    put32(b + 0x214 + 16, 0x10c0);
    strcpy((char *)b + 0x260, module);
    for (i = 0; i < n; ++i) {
        put32(b + 0x2c0 + width * i, (unsigned long)(pos - 0x200 + 0x1000));
        strcpy((char *)b + pos + 2, names[i]);
        pos += strlen(names[i]) + 3;
    }
}

/* /WKN6: the function check counts what WKN6.SYS binds itself: the NDIS 6
 * layer's ndis.sys names and the kernel names of its WDM 6.00 table; a name
 * neither it nor the system has stays missing; without /WKN6 nothing changes. */
static void wkn6_served(void)
{
    static const char *const targets[] = {"w2k", "xp", "ws03"};
    static const char *const ndis[] = {"NdisMRegisterMiniportDriver",
                                       "NdisMIndicateReceiveNetBufferLists", "NdisNoSuchCall"};
    static const char *const kernel[] = {"PoRegisterPowerSettingCallback",
                                         "PoUnregisterPowerSettingCallback", "sscanf_s", "KeNoSuchCall",
                                         "IoRequestDeviceEjectEx"};
    unsigned char b[1536];
    size_t i;
    int x64;
    Fs fs;
    for (x64 = 0; x64 < 2; ++x64)
        for (i = x64; i < COUNT(targets); ++i) {
            const char *arch = x64 ? "x64" : "x86";
            image(b, x64, "ndis.sys", ndis, COUNT(ndis), 0);
            kernel_imports(b, x64, kernel, COUNT(kernel));
            if (x64)
                wkn6_fixture64(&fs, NULL, NULL, 1, "NdisMRegisterMiniportDriver");
            else
                wkn6_fixture(&fs, NULL, NULL, 0, "NdisMRegisterMiniportDriver");
            refill(&fs, x64 ? "/in/disk/amd64/vendor.sys" : "/in/disk/drivers/vendor.sys", b, sizeof(b));
            CHECK(targets[i], wkn6_run(&fs, targets[i], arch) != 2 && *inf(&fs));
            CHECK("WKN6 the layer's NDIS 6 names are served by the loader",
                  strstr(report(&fs), "I2 WKN6.SYS loader: ndis.sys!NdisMRegisterMiniportDriver") &&
                  strstr(report(&fs), "I2 WKN6.SYS loader: ndis.sys!NdisMIndicateReceiveNetBufferLists") &&
                  !strstr(fs.console, "ndis.sys!NdisMRegisterMiniportDriver"));
            CHECK("WKN6 the WDM 6.00 table's kernel names are served by the loader",
                  strstr(report(&fs), "I2 WKN6.SYS loader: ntoskrnl.exe!PoRegisterPowerSettingCallback") &&
                  strstr(report(&fs), "I2 WKN6.SYS loader: ntoskrnl.exe!PoUnregisterPowerSettingCallback") &&
                  strstr(report(&fs), "I2 WKN6.SYS loader: ntoskrnl.exe!sscanf_s") &&
                  !strstr(fs.console, "ntoskrnl.exe!sscanf_s") && !strstr(fs.console, "PowerSettingCallback"));
            CHECK("WKN6 a name nobody serves stays in the list",
                  strstr(fs.console, "ndis.sys!NdisNoSuchCall") &&
                  strstr(fs.console, "ntoskrnl.exe!KeNoSuchCall"));
            CHECK("WKN6 a WKW120.SYS 6.00 tier name WKN6's table lacks stays in the list",
                  strstr(fs.console, "ntoskrnl.exe!IoRequestDeviceEjectEx") &&
                  !strstr(report(&fs), "loader: ntoskrnl.exe!IoRequestDeviceEjectEx"));
            clear(&fs);
        }
    {
        static const char *const version[] = {"RtlGetVersion"};
        static const char *const usbd[] = {"USBD_ValidateConfigurationDescriptor",
                                           "USBD_GetRegistryKeyValue", "USBD_NoSuchCall"};
        image(b, 0, "ndis.sys", ndis, 1, 0);
        kernel_imports(b, 0, version, COUNT(version));
        wkn6_fixture(&fs, NULL, NULL, 0, "NdisMRegisterMiniportDriver");
        refill(&fs, "/in/disk/drivers/vendor.sys", b, sizeof(b));
        CHECK("WKN6 on 2000 does not credit RtlGetVersion, which its table lacks",
              wkn6_run(&fs, "w2k", "x86") != 2 &&
              !strstr(report(&fs), "loader: ntoskrnl.exe!RtlGetVersion") &&
              strstr(report(&fs), "ntoskrnl.exe!RtlGetVersion"));
        clear(&fs);
        image(b, 0, "ndis.sys", ndis, 1, 0);
        module_imports(b, 0, "usbd.sys", usbd, COUNT(usbd));
        wkn6_fixture(&fs, NULL, NULL, 0, "NdisMRegisterMiniportDriver");
        refill(&fs, "/in/disk/drivers/vendor.sys", b, sizeof(b));
        CHECK("WKN6 on XP credits the Windows 7 usbd.sys names it answers itself",
              wkn6_run(&fs, "xp", "x86") != 2 &&
              strstr(report(&fs), "I2 WKN6.SYS loader: usbd.sys!USBD_ValidateConfigurationDescriptor") &&
              strstr(report(&fs), "I2 WKN6.SYS loader: usbd.sys!USBD_GetRegistryKeyValue") &&
              strstr(fs.console, "usbd.sys!USBD_NoSuchCall"));
        clear(&fs);
    }
    image(b, 0, "ndis.sys", ndis, COUNT(ndis), 0);
    kernel_imports(b, 0, kernel, COUNT(kernel));
    wkn6_fixture(&fs, NULL, NULL, 0, "NdisMRegisterMiniportDriver");
    refill(&fs, "/in/disk/drivers/vendor.sys", b, sizeof(b));
    CHECK("without /WKN6 the loader serves nothing",
          target(&fs, "xp", "x86") != 2 && !strstr(report(&fs), "WKN6.SYS loader") &&
          strstr(fs.console, "ndis.sys!NdisMRegisterMiniportDriver") &&
          strstr(fs.console, "ntoskrnl.exe!sscanf_s"));
    clear(&fs);
}

static void wkn6_loader_cache(void)
{
    Fs fs;
    char other[sizeof(wkn6_inf) + 32], first[13], second[13], path[128];
    Item *vendor;
    wkn6_fixture(&fs, NULL, NULL, 0, "NdisMRegisterMiniportDriver");
    strcpy(other, wkn6_inf);
    CHECK("WKN6 second INF uses separate vendor media",
          replace_once(other, sizeof(other), "\\vendor.sys", "\\other.sys") &&
          replace_once(other, sizeof(other), "vendor.sys,,,2", "other.sys,,,2") &&
          replace_once(other, sizeof(other), "vendor.sys=1,drivers", "other.sys=1,drivers"));
    vendor = find(&fs, "/in/disk/drivers/vendor.sys");
    item(&fs, "/in/disk/drivers/other.sys", vendor->data, vendor->size);
    string_file(&fs, "/in/other.inf", other);
    CHECK("WKN6 shares one loader read across two INFs",
          wkn6_run(&fs, "xp", "x86") != 2 && fs.driver_reads == 1 && fs.driver_releases == 1);
    if (wkn6_loader_from(inf(&fs), first) && wkn6_loader_from(text(&fs, "/out/other.inf"), second)) {
        CHECK("WKN6 generates two loader leaves in one run", strcmp(first, second));
        sprintf(path, "/out/disk/drivers/%s", first);
        same(&fs, path, fs.loader, sizeof(fs.loader), "WKN6 first cached loader copy");
        sprintf(path, "/out/disk/drivers/%s", second);
        same(&fs, path, fs.loader, sizeof(fs.loader), "WKN6 second cached loader copy");
    } else {
        CHECK("WKN6 both converted INFs bind a loader", 0);
    }
    clear(&fs);
}

static void wkn6_source_precedence(void)
{
    Fs fs;
    const char *arches[] = {"x86", "x64"};
    const char *source[] = {"/in/disk/drivers/vendor.sys", "/in/disk/amd64/vendor.sys"};
    const char *input[] = {"/in/i386/vendor.sys", "/in/amd64/drivers/vendor.sys"};
    const char *output[] = {"/out/i386", "/out/amd64/drivers"};
    char leaf[13], line[128], path[128];
    Item *original;
    size_t i, j;
    for (i = 0; i < COUNT(arches); ++i) {
        wkn6_fixture64(&fs,
                       "[SourceDisksFiles.x86]\nvendor.sys=1,drivers\nWdfCoInstaller01009.dll=1\n"
                       "[SourceDisksFiles.amd64]\nvendor.sys=1,amd64\nWdfCoInstaller01009.dll=1\n"
                       "[SourceDisksNames]\n1=\"Driver disk\",,,disk\n",
                       "[SourceDisksFiles]\nvendor.sys=1\nWdfCoInstaller01009.dll=1\n"
                       "[SourceDisksFiles.amd64]\nvendor.sys=1,drivers\n"
                       "[SourceDisksNames]\n1=\"Driver disk\",,,\\i386\n"
                       "[SourceDisksNames.amd64]\n1=\"Driver disk\",,,\\amd64\n",
                       1, "NdisMRegisterMiniportDriver");
        for (j = 0; j < COUNT(source); ++j) {
            original = find(&fs, source[j]);
            item(&fs, input[j], original->data, original->size);
        }
        string_file(&fs, "/in/i386/WdfCoInstaller01009.dll", "coinstaller");
        CHECK("WKN6 takes the target source file and disk rows",
              wkn6_run(&fs, "xp", arches[i]) != 2 && *inf(&fs) &&
              find(&fs, output[i]) && !find(&fs, output[1 - i]));
        if (i == 1 && wkn6_loader_from(inf(&fs), leaf)) {
            sprintf(line, "%s = 1\r\n", leaf);
            CHECK("WKN6 keeps the plain loader source row", strstr(inf(&fs), line));
            sprintf(line, "%s = 1,drivers\r\n", leaf);
            CHECK("WKN6 keeps the decorated loader source row", strstr(inf(&fs), line));
            sprintf(path, "%s/%s", output[i], leaf);
            same(&fs, path, fs.loader, sizeof(fs.loader), "WKN6 uses the decorated loader media path");
        }
        clear(&fs);
    }
}

static void wkn6_x64(void)
{
    Fs fs;
    char loader_leaf[13];
    const char *targets[] = {"xp", "ws03"};
    const char *registration = "NdisMRegisterMiniportDriver";
    const char *name, *end, *written;
    char service[80] = "", line[256], path[256];
    Item *original;
    size_t i;
    for (i = 0; i < COUNT(targets); ++i) {
        wkn6_fixture64(&fs, NULL, NULL, 1, registration);
        CHECK("WKN6 x64 package written", wkn6_run(&fs, targets[i], "x64") != 2 && *inf(&fs));
        written = inf(&fs);
        name = strstr(written, "WkNdis6Image,0,\"rdcwkn6_");
        CHECK("WKN6 x64 vendor image binding", name != NULL);
        if (name) {
            name += strlen("WkNdis6Image,0,\"");
            end = strstr(name, ".sys\"");
            CHECK("WKN6 x64 leaf", end && end - name < (int)sizeof(service));
            if (end && end - name < (int)sizeof(service)) {
                if (!i) {
                    memcpy(service, name, (size_t)(end - name));
                    service[end - name] = 0;
                }
                CHECK("WKN6 x64 naming across targets", strlen(service) == (size_t)(end - name) &&
                      !strncmp(service, name, strlen(service)));
                sprintf(line, "AddService = %s,0x2,Svc.Install", service);
                CHECK("WKN6 x64 associated service", strstr(written, line));
                sprintf(line, "HKR,Parameters,WkNdis6Conversion,2,\"%s\"", service);
                CHECK("WKN6 x64 marks the associated service", strstr(written, line));
                sprintf(line, "HKR,Ndi,Service,0,\"%s\"", service);
                CHECK("WKN6 x64 Ndi service", strstr(written, line));
                sprintf(line, "%s.sys = 1,amd64", service);
                CHECK("WKN6 x64 takes the amd64 source mapping", strstr(written, line));
                sprintf(path, "/out/disk/amd64/%s.sys", service);
                original = find(&fs, "/in/disk/amd64/vendor.sys");
                same(&fs, path, original->data, original->size, "WKN6 x64 vendor bytes");
                sprintf(path, "/out/disk/drivers/%s.sys", service);
                CHECK("WKN6 x64 copies no x86 image", !find(&fs, path) &&
                      !find(&fs, "/out/disk/drivers/vendor.sys") &&
                      !find(&fs, "/out/disk/amd64/vendor.sys"));
            }
        }
        CHECK("WKN6 x64 keeps the amd64 models", strstr(written, "[Models.NTamd64]\r\n") &&
              strstr(written, "X64 Device") && !strstr(written, "XP Device") &&
              !strstr(written, "Models.NTx86"));
        CHECK("WKN6 x64 service settings", strstr(written, "ServiceType = 1") &&
              strstr(written, "StartType = 3") && strstr(written, "LoadOrderGroup=NDIS") &&
              !strstr(written, "WKN6.SYS") && !find(&fs, "/out/WKN6.SYS"));
        {
            char leaf[13] = "";
            wkn6_check_loader(&fs, "amd64", 0, leaf);
        }
        CHECK("WKN6 x64 drops the WDF coinstaller", !strstr(written, "KmdfService") &&
              !strstr(written, "KmdfLibraryVersion") && !strstr(written, "CoInstallers32") &&
              !strstr(written, "Install.NT.Wdf") && !find(&fs, "/out/disk/WdfCoInstaller01009.dll"));
        CHECK("WKN6 x64 reports each coinstaller change",
              strstr(report(&fs), "W14 [Install.NT.Wdf] KmdfService=%Svc%,Wdf.Install -> dropped") &&
              strstr(report(&fs), "W14 [Wdf.Reg] HKR,,CoInstallers32") &&
              strstr(report(&fs), "framework coinstaller omitted") &&
              strstr(report(&fs), "W14 [Wdf.Copy] WdfCoInstaller01009.dll -> dropped"));
        CHECK("WKN6 x64 removes just virtual Wi-Fi", strstr(written, "KS.Registration") &&
              !strstr(written, "VWiFiBus.") && !strstr(written, "netvwifibus.inf"));
        clear(&fs);

        wkn6_fixture64(&fs, NULL, NULL, 1, registration);
        CHECK("x64 native conversion stays native", target(&fs, targets[i], "x64") <= 1 &&
              strstr(inf(&fs), "ServiceBinary=%12%\\vendor.sys") &&
              !strstr(inf(&fs), "WkNdis6") && !strstr(report(&fs), "WKN6 install:") &&
              !fs.driver_reads &&
              find(&fs, "/out/disk/amd64/vendor.sys"));
        clear(&fs);
    }
    /* x86 WKN6 on the same package keeps the KMDF closure and the x86 image. */
    wkn6_fixture64(&fs, NULL, NULL, 1, registration);
    CHECK("x86 WKN6 beside amd64 sections keeps KMDF", wkn6_run(&fs, "xp", "x86") != 2 &&
          strstr(inf(&fs), "KmdfLibraryVersion=1.9") && strstr(inf(&fs), "CoInstallers32") &&
          find(&fs, "/out/disk/WdfCoInstaller01009.dll") && strstr(report(&fs), "WKN6 install:") &&
          strstr(inf(&fs), "= 1,drivers") && !strstr(inf(&fs), "amd64"));
    clear(&fs);

    /* The Windows 7 packages of the Realtek T2UB and RTL8157 decorate their
     * amd64 models for 6.1, which XP x64 and Server 2003 x64 do not match. */
    wkn6_fixture64(&fs, "Maker=Models,NTx86.5.1,NTamd64\n", "Maker=Models,NTx86.6.1,NTamd64.6.1\n",
                   1, registration);
    {
        Item *dev = find(&fs, "/in/dev.inf");
        char decorated[sizeof(wkn6_inf) + 1024];
        snprintf(decorated, sizeof(decorated), "%.*s", (int)dev->size, (const char *)dev->data);
        CHECK("WKN6 x64 fixture for 6.1",
              replace_once(decorated, sizeof(decorated), "[Models.NTamd64]", "[Models.NTamd64.6.1]"));
        free(dev->data);
        dev->size = strlen(decorated);
        dev->data = malloc(dev->size + 1);
        CHECK("WKN6 x64 fixture for 6.1 stored", dev->data != NULL);
        if (!dev->data) {
            dev->size = 0;
            clear(&fs);
            return;
        }
        memcpy(dev->data, decorated, dev->size + 1);
    }
    CHECK("WKN6 x64 takes 6.1-decorated amd64 models", wkn6_run(&fs, "xp", "x64") != 2 &&
          strstr(inf(&fs), "Maker = Models,NTamd64\r\n") && strstr(inf(&fs), "X64 Device") &&
          strstr(inf(&fs), "ServiceBinary = %12%\\W6"));
    clear(&fs);
    wkn6_fixture64(&fs, "CopyFiles=Wdf.Copy", "CopyFiles=@WdfCoInstaller01009.dll", 1, registration);
    CHECK("WKN6 x64 drops a direct coinstaller copy", wkn6_run(&fs, "xp", "x64") != 2 &&
          !strstr(inf(&fs), "WdfCoInstaller01009.dll,") && !strstr(inf(&fs), "@WdfCoInstaller") &&
          !find(&fs, "/out/disk/WdfCoInstaller01009.dll"));
    clear(&fs);
    wkn6_fixture64(&fs, "\"WdfCoInstaller01009.dll,WdfCoInstaller\"",
                   "\"vendorco.dll,VendorEntry\",\"WdfCoInstaller01009.dll,WdfCoInstaller\"",
                   1, registration);
    CHECK("WKN6 x64 keeps a vendor coinstaller beside the dropped framework one",
          wkn6_run(&fs, "xp", "x64") != 2 &&
          strstr(inf(&fs), "CoInstallers32,0x10000,\"vendorco.dll,VendorEntry\"") &&
          !strstr(inf(&fs), "WdfCoInstaller01009.dll,WdfCoInstaller"));
    clear(&fs);

    wkn6_fixture64(&fs, NULL, NULL, 0, registration);
    CHECK("WKN6 x64 refuses an x86 vendor image", wkn6_run(&fs, "xp", "x64") == 2 &&
          !find(&fs, "/out") && strstr(fs.console, "WKN6 needs PE32+ x64"));
    clear(&fs);
    wkn6_fixture64(&fs, NULL, NULL, 1, "NdisMRegisterMiniport");
    CHECK("WKN6 x64 refuses a driver that is not an NDIS 6 miniport",
          wkn6_run(&fs, "ws03", "x64") == 2 && !find(&fs, "/out") &&
          strstr(fs.console, "ndis.sys!NdisMRegisterMiniportDriver"));
    clear(&fs);
    wkn6_fixture(&fs, NULL, NULL, 1, registration);
    CHECK("WKN6 x64 refuses an INF without amd64 models", wkn6_run(&fs, "xp", "x64") == 2 &&
          !find(&fs, "/out") && strstr(fs.console, "WKN6 needs an amd64 (NTamd64) models section") &&
          strstr(fs.console, "No INF has models for the requested target."));
    clear(&fs);
    /* A package with an x86-only INF beside the x64 one: that INF is left
     * out, as in any x64 conversion, and the x64 one is converted. */
    wkn6_fixture64(&fs, NULL, NULL, 1, registration);
    string_file(&fs, "/in/x86only.inf", wkn6_inf);
    CHECK("WKN6 x64 leaves out an x86-only INF beside an x64 one",
          wkn6_run(&fs, "xp", "x64") != 2 && wkn6_loader_from(inf(&fs), loader_leaf) &&
          !find(&fs, "/out/x86only.inf") &&
          strstr(report(&fs), "WKN6 needs an amd64 (NTamd64) models section for x64; not written: x86only.inf"));
    clear(&fs);
    wkn6_fixture64(&fs, "Class=Net", "Class=System", 1, registration);
    CHECK("WKN6 x64 refuses a non-network INF", wkn6_run(&fs, "xp", "x64") == 2 && !find(&fs, "/out"));
    clear(&fs);
    wkn6_fixture64(&fs, "1=\"Driver disk\",,,disk", "1=\"Driver disk\",vendor.cab,,disk,0x10,vendor.tag",
                   1, registration);
    CHECK("WKN6 x64 rejects forced cabinet media on Server 2003",
          wkn6_run(&fs, "ws03", "x64") == 2 && !find(&fs, "/out"));
    clear(&fs);
    wkn6_fixture64(&fs, NULL, NULL, 1, registration);
    CHECK("WKN6 x86 Server 2003 keeps KMDF and the x86 image beside amd64 sections",
          wkn6_run(&fs, "ws03", "x86") != 2 && strstr(inf(&fs), "KmdfLibraryVersion=1.9") &&
          strstr(inf(&fs), "CoInstallers32") && find(&fs, "/out/disk/WdfCoInstaller01009.dll") &&
          strstr(inf(&fs), "= 1,drivers") && strstr(report(&fs), "WKN6 install:"));
    clear(&fs);
    wkn6_fixture64(&fs, NULL, NULL, 1, registration);
    CHECK("WKN6 refuses Windows 2000 x64, which is no target of the converter",
          wkn6_run(&fs, "w2k", "x64") == 2 && !find(&fs, "/out") &&
          strstr(fs.console, "Unsupported target system or architecture"));
    CHECK("WKN6 refuses Vista x64 with the target message", wkn6_run(&fs, "vista", "x64") == 2 &&
          !find(&fs, "/out") &&
          strstr(fs.console, "/WKN6 requires a Windows 2000 x86, XP or Server 2003 target"));
    CHECK("WKN6 refuses Windows 7 x64", wkn6_run(&fs, "w7", "x64") == 2 && !find(&fs, "/out"));
    clear(&fs);
}

static void renamed_vendor_sections(void)
{
    const char *systems[] = {"w98se", "me"};
    const char input[] =
        "[Version]" N "Signature = \"$Windows NT$\"" N
        "[Manufacturer]" N "Maker = %ModelsName%" N
        "[Manufacturer_models_section_long]" N
        "Device = \"%InstallName%\",PCI\\VEN_8086&DEV_4229&SUBSYS_11028086" N
        "Other = Other,PCI\\VEN_8086&DEV_9999" N
        "[Install_MPCIEX_GEN_4965_AGN_W2K_RoW]" N
        "Needs = %HelperName%,External.Install" N
        "Include = external.inf" N
        "AddReg = 1234567890123456789012345678901,12345678901234567890123456789012" N
        "CopyFiles = \\" N " \"%CopyList%\",@direct.dat" N
        "[Install_MPCIEX_GEN_4965_AGN_W2K_RoW.LogConfig]" N "ConfigPriority = NORMAL" N
        "[Some_Helper_Section_With_A_Long_Name]" N "CopyFiles = @helper.dat" N
        "[CopyFiles_long_driver_list_section]" N "driver.dat" N
        "[1234567890123456789012345678901]" N "HKR,,Short,,%CopyList%" N
        "[12345678901234567890123456789012]" N "HKR,,Long,,1" N
        "[Other]" N "CopyFiles = @other.dat" N
        "[DestinationDirs]" N "\"%CopyList%\" = 11" N
        "[Strings]" N "ModelsName = Manufacturer_models_section_long" N
        "InstallName = Install_MPCIEX_GEN_4965_AGN_W2K_RoW" N
        "HelperName = SOME_HELPER_SECTION_WITH_A_LONG_NAME" N
        "CopyList = COPYFILES_LONG_DRIVER_LIST_SECTION" N;
    const char *id[] = {"/device:PCI\\VEN_8086&DEV_4229&SUBSYS_11028086"};
    char inst[40], models_name[40], list[40], need[40], logconf[64], expected[128];
    Fs fs;
    size_t i;
    strcpy(inst, dp_name("Install_MPCIEX_GEN_4965_AGN_W2K_RoW", ".INFCONV.Install"));
    strcpy(models_name, dp_name("Manufacturer_models_section_long", ".INFCONV.Section"));
    strcpy(list, dp_name("CopyFiles_long_driver_list_section", ".INFCONV.Section"));
    strcpy(need, dp_name("Some_Helper_Section_With_A_Long_Name", ".INFCONV.Section"));
    sprintf(logconf, "%s.LogConfig", inst);
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        choose_run(&fs, systems[i], id, 1);
        sprintf(expected, "Device = %s,PCI\\VEN_8086&DEV_4229&SUBSYS_11028086", inst);
        CHECK("W19 Manufacturer and model targets reach the shortened sections",
              strstr(section_of(inf(&fs), models_name), expected));
        CHECK("W19 Manufacturer names the renamed models section",
              strstr(section_of(inf(&fs), "Manufacturer"), models_name));
        CHECK("W19 an implicit install sibling retains its suffix",
              strstr(section_of(inf(&fs), logconf), "ConfigPriority = NORMAL"));
        sprintf(expected, "Needs = %s,External.Install", need);
        CHECK("W19 local and unresolved external Needs retain their meaning",
              strstr(section_of(inf(&fs), inst), expected) &&
              strstr(section_of(inf(&fs), need), "@helper.dat"));
        sprintf(expected, "CopyFiles = %s,@direct.dat", list);
        CHECK("W19 a quoted string-expanded continued copy operand is renamed",
              strstr(section_of(inf(&fs), inst), expected) &&
              strstr(section_of(inf(&fs), list), "driver.dat"));
        sprintf(expected, "%s = 11", list);
        CHECK("W19 the DestinationDirs key follows the copy list",
              strstr(section_of(inf(&fs), "DestinationDirs"), expected));
        CHECK("W19 the 31-character header and unrelated string use survive",
              strstr(section_of(inf(&fs), "1234567890123456789012345678901"), "HKR,,Short,,%CopyList%") &&
              strstr(section_of(inf(&fs), "Strings"), "CopyList = COPYFILES_LONG_DRIVER_LIST_SECTION") &&
              !strstr(inf(&fs), "[12345678901234567890123456789012]"));
        CHECK("S9 the exact Dell hardware ID excludes the unrelated model",
              !strstr(inf(&fs), "DEV_9999"));
        clear(&fs);
    }
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    choose_run(&fs, "xp", id, 1);
    CHECK("W19 the NT target keeps vendor names", strstr(inf(&fs), "[Install_MPCIEX_GEN_4965_AGN_W2K_RoW]") &&
          strstr(inf(&fs), "[12345678901234567890123456789012]"));
    clear(&fs);
}

static void renamed_win_install(void)
{
    const char base[] = "Install_name_with_31_characters";
    char input[2048], taken[40], renamed[48], decorated[56], expected[100];
    Fs fs;
    strcpy(taken, dp_name(base, ".INFCONV.Install"));
    sprintf(renamed, "%s_2", taken);
    sprintf(decorated, "%s.Win", renamed);
    sprintf(input, "[Version]" N "Signature = \"$Windows NT$\"" N
            "[Manufacturer]" N "V = M" N "[M]" N "D = %s,USB\\VID_0001" N
            "[%s.Win]" N "AddReg = %s" N "[%s]" N "HKR,,Value,0,1" N,
            base, base, taken, taken);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    target(&fs, "w98se", "x86");
    sprintf(expected, "D = %s,USB\\VID_0001", renamed);
    CHECK("W19 the .Win install keeps its suffix and avoids a reserved name",
          strstr(section_of(inf(&fs), "M"), expected) &&
          strstr(section_of(inf(&fs), decorated), taken));
    CHECK("W19 the reserved maker name still has its own contents",
          strstr(section_of(inf(&fs), taken), "HKR,,Value,0,1"));
    clear(&fs);
}

static void empty_and_page_lists_9x(void)
{
    const char *systems[] = {"w98se", "me", "xp"};
    const char input[] =
        "[Version]" N "Signature = \"$Windows NT$\"" N "Class = Net" N
        "[Manufacturer]" N "V = M" N "[M]" N "D = I, PCI\\VEN_1&DEV_2" N
        "[I]" N "AddReg = R, Reg_CoInstaller32, Reg_NCPA32, EmptyReg, KeepEmpty" N
        "CopyFiles = DriverFiles, CopyFiles_NCPA32, @WdfCoInstaller01011.dll, EmptyFiles, @direct.dat, External.Copy" N
        "Needs = Helper, KeepEmpty" N
        "[I.Services]" N "AddService = W, 2, S" N "[S]" N "ServiceBinary = %12%\\w.sys" N
        "[R]" N "HKR,Ndi\\Interfaces,LowerRange,0,ethernet" N
        "[Reg_CoInstaller32]" N "HKR,,CoInstallers32,0x00010000,\"NETw4c32.dll,ClassCoInstallerEntryPoint\"" N
        "[Reg_NCPA32]" N "HKR,,EnumPropPages32,0,\"NETw4c32.dll,AddWirelessPPToNCPA\"" N
        "[EmptyReg]" N "[KeepEmpty]" N "[EmptyFiles]" N
        "[Helper]" N "CopyFiles = EmptyFiles" N "Reboot = 1" N
        "[DriverFiles]" N "w.sys" N
        "[CopyFiles_NCPA32]" N "NETw4c32.dll, , ,2" N "NETw4r32.dll,,,2" N
        "[DestinationDirs]" N "DriverFiles = 12" N "CopyFiles_NCPA32 = 11" N "EmptyFiles = 11" N
        "[SourceDisksFiles]" N "NETw4c32.dll = 1" N "NETw4r32.dll = 1" N "w.sys = 1" N;
    Fs fs;
    size_t i;
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        string_file(&fs, "/in/w.sys", "image");
        string_file(&fs, "/in/NETw4c32.dll", "image");
        string_file(&fs, "/in/NETw4r32.dll", "image");
        choose_run(&fs, systems[i], NULL, 0);
        if (i < 2) {
            CHECK("W22 empty lists, their operands and obsolete directory keys are gone",
                  !strstr(inf(&fs), "Reg_CoInstaller32") && !strstr(inf(&fs), "Reg_NCPA32") &&
                  !strstr(inf(&fs), "EmptyReg") && !strstr(inf(&fs), "EmptyFiles"));
            CHECK("W22 a directive with no surviving list is gone",
                  !strstr(section_of(inf(&fs), "Helper"), "CopyFiles") &&
                  strstr(section_of(inf(&fs), "Helper"), "Reboot = 1"));
            CHECK("W22 keeps a shared empty section and unresolved or single-file operands",
                  strstr(inf(&fs), "[KeepEmpty]") && strstr(inf(&fs), "AddReg = R,KeepEmpty,DP") &&
                  strstr(inf(&fs), "CopyFiles = DriverFiles,@direct.dat,External.Copy"));
            CHECK("W22 and W14 both report removals from the same CopyFiles directive",
                  strstr(report(&fs), "W22 [I] CopyFiles = DriverFiles, CopyFiles_NCPA32, @WdfCoInstaller01011.dll") &&
                  strstr(report(&fs), "W14 [I] CopyFiles = DriverFiles, CopyFiles_NCPA32, @WdfCoInstaller01011.dll"));
            CHECK("W22 only the known Intel page payload is omitted from setup and staging",
                  !strstr(inf(&fs), "CopyFiles_NCPA32") && !strstr(inf(&fs), "NETw4c32.dll") &&
                  !strstr(inf(&fs), "NETw4r32.dll") && !find(&fs, "/out/NETw4c32.dll") &&
                  !find(&fs, "/out/NETw4r32.dll") && find(&fs, "/out/w.sys"));
            CHECK("W9 the surviving loader registration exposes Ethernet ndis3",
                  strstr(inf(&fs), "HKR,,DeviceVxDs,,w.sys") &&
                  strstr(inf(&fs), "UpperRange,,\"ndis3,ndis4,ndis5\"") &&
                  strstr(inf(&fs), "LowerRange,,ethernet"));
        } else {
            CHECK("W22 the NT package retains its property page files and registration",
                  strstr(inf(&fs), "[CopyFiles_NCPA32]") && strstr(inf(&fs), "EnumPropPages32") &&
                  find(&fs, "/out/NETw4c32.dll") && find(&fs, "/out/NETw4r32.dll"));
        }
        clear(&fs);
    }
}

/* The Windows 7 Intel 4965AGN package's shape (netw5v32.inf: UTF-16, the
 * NTx86.6.1 models, the 37-character Vista install section with its .HW and
 * .Services siblings, the empty co-installer and page lists, NDIS 6 Net
 * values) with an NDIS 6 image, converted for one device on 98 SE and Me:
 * the INF a user selects with Have Disk, unedited. */
static const char *const route_b_4965_id[] = {"/device:PCI\\VEN_8086&DEV_4229&SUBSYS_11028086"};

static void route_b_4965_fixture(Fs *fs, const char *disk_rows)
{
    static const char base[] =
        "[version]" N "Signature   = \"$Windows NT$\"" N "Compatible  = 1" N "Class       = net" N
        "ClassGUID   = {4d36e972-e325-11ce-bfc1-08002be10318}" N "Provider    = %MSFT%" N
        "[Manufacturer]" N "%COMPANY_NAME% = Device, NTx86.6.1" N
        "[Device.NTx86.6.1]" N
        "%NIC_4965% = Install_MPCIEX_GEN_4965_AGN_VISTA_RoW    ,   PCI\\VEN_8086&DEV_4229&SUBSYS_11028086 ; RoW" N
        "%NIC_4965% = Install_MPCIEX_GEN_4965_AGN_VISTA_JPN    ,   PCI\\VEN_8086&DEV_4229&SUBSYS_11208086 ; JPN" N
        "[Install_MPCIEX_GEN_4965_AGN_VISTA_RoW]" N
        "AddReg         = Reg_Common, Reg_NDIS_VISTA, Reg_CoInstaller32, Reg_NDI" N
        "Characteristics = 0x84; NCF_HAS_UI, NCF_PHYSICAL" N "BusType         = 5; PCI bus" N
        "CopyFiles       = CopyFiles_Driver_VISTA, CopyFiles_NCPA32" N
        "*IfType = 71             ; IF_TYPE_IEEE80211" N
        "[Install_MPCIEX_GEN_4965_AGN_VISTA_RoW.HW]" N "AddReg      = MSI_NDIS.reg" N
        "[Install_MPCIEX_GEN_4965_AGN_VISTA_RoW.Services]" N
        "AddService      = netw5v32, 2, NIC_Service_VISTA" N
        "[Install_MPCIEX_GEN_4965_AGN_VISTA_JPN]" N "AddReg = Reg_Common" N
        "CopyFiles = CopyFiles_Driver_VISTA" N
        "[Reg_Common]" N "HKR,,RadioEnable,0x00010001,1" N
        "[Reg_NDIS_VISTA]" N "HKR, Ndi\\Interfaces,  UpperRange,   0, \"ndis5,wifipro\"" N
        "HKR, Ndi\\Interfaces,  LowerRange,   0, \"ethernet,wlan\"" N "HKR, Ndi, Service, 0, \"netw5v32\"" N
        "[Reg_NDI]" N "HKR, Ndi\\params\\IbssChannel, ParamDesc, 0, \"Ad Hoc Channel\"" N
        "[Reg_CoInstaller32]" N
        "[MSI_NDIS.reg]" N "HKR, \"Interrupt Management\", 0x00000010" N
        "[NIC_Service_VISTA]" N "ServiceType = 1" N "StartType = 3" N "ErrorControl = 1" N
        "ServiceBinary = %12%\\netw5v32.sys" N
        "[CopyFiles_Driver_VISTA]" N "netw5v32.sys,,,2" N
        "[CopyFiles_NCPA32]" N
        "[SourceDisksFiles]" N "netw5v32.sys   = 1,," N
        "[DestinationDirs]" N "DefaultDestDir            = 11 ; Windows\\System32" N
        "CopyFiles_Driver_VISTA=12;Windows\\System32\\Drivers" N "CopyFiles_NCPA32          = 11" N
        "[Strings]" N "MSFT = \"Microsoft\"" N "COMPANY_NAME = \"Intel\"" N
        "NIC_4965 = \"Intel(R) Wireless WiFi Link 4965AGN\"" N "SOURCEDISK1 = \"Disk\"" N;
    char input[sizeof(base) + 128];
    int length = snprintf(input, sizeof(input), "%s[SourceDisksNames]" N "%s", base, disk_rows);
    if (length < 0 || (size_t)length >= sizeof(input))
        abort();
    setup(fs);
    utf16(fs, "/in/dev.inf", input);
}

static void route_b_4965_9x(void)
{
    static const char *const systems[] = {"w98se", "me", "xp"};
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    unsigned char b[1536];
    char hash[100], expected[160];
    const char *converted, *install;
    size_t i;
    Fs fs;
    image(b, 0, "NDIS.SYS", modern, COUNT(modern), 0);
    adoption_digest(b, sizeof(b), hash);
    install = dp_name("Install_MPCIEX_GEN_4965_AGN_VISTA_RoW", ".INFCONV.Install");
    for (i = 0; i < COUNT(systems); ++i) {
        route_b_4965_fixture(&fs, "1=%SOURCEDISK1%,," N);
        item(&fs, "/in/netw5v32.sys", b, sizeof(b));
        CHECK(systems[i], choose_run(&fs, systems[i], route_b_4965_id, 1) != 2);
        converted = inf(&fs);
        if (i == 2) {
            CHECK("4965 the NT target keeps the vendor install name and adds no 9x hook",
                  strstr(converted, "[Install_MPCIEX_GEN_4965_AGN_VISTA_RoW]") &&
                  !strstr(converted, "WKN6ADPT.DLL"));
            clear(&fs);
            continue;
        }
        sprintf(expected, "%%NIC_4965%% = %s,PCI\\VEN_8086&DEV_4229&SUBSYS_11028086", install);
        CHECK("4965 the model row and the header name the short install section",
              !strcmp(install, "DPCF50CFA5") && strstr(section_of(converted, "Device"), expected) &&
              occurrences(converted, "Install_MPCIEX_GEN_4965_AGN_VISTA") == 0 &&
              strstr(section_of(converted, install), "CopyFiles = CopyFiles_Driver_VISTA"));
        CHECK("4965 only the chosen device is written", !strstr(converted, "SUBSYS_11208086"));
        CHECK("4965 the empty co-installer and page lists are gone",
              !strstr(converted, "Reg_CoInstaller32") && !strstr(converted, "CopyFiles_NCPA32"));
        CHECK("4965 the install section reaches the route B hook and the image's digest",
              strstr(section_of(converted, install),
                     "AddReg = Reg_Common,Reg_NDIS_VISTA,Reg_NDI,DP0302DFDC" N) &&
              strstr(section_of(converted, "DP0302DFDC"), ROUTE_B_HOOK) &&
              occurrences(converted, hash) == 1 &&
              strstr(converted, "HKR,,DeviceVxDs,,netw5v32.sys" N) &&
              strstr(converted, "UpperRange,,\"ndis3,ndis4,ndis5\"") &&
              strstr(converted, "LowerRange,,ethernet" N));
        CHECK("4965 the image is copied unchanged and no kit file is staged",
              find(&fs, "/out/netw5v32.sys") &&
              !memcmp(find(&fs, "/out/netw5v32.sys")->data, b, sizeof(b)) &&
              !find(&fs, "/out/WKN6ADPT.DLL"));
        CHECK("4965 the report names the rename and suggests no hand step",
              strstr(report(&fs), "short 9x section name") &&
              !strstr(report(&fs), "W19 section name longer") &&
              !strstr(report(&fs), "ndis51 adopt"));
        clear(&fs);
    }
}

static void route_b_disk_root_9x(void)
{
    static const char *const systems[] = {"w98se", "me"};
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    static const struct {
        const char *rows;
        int accepted;
    } cases[] = {
        {"1=%SOURCEDISK1%,,,\\i386" N, 1},
        {"1=%SOURCEDISK1%,,,wrong" N "[SourceDisksNames.x86]" N "1=%SOURCEDISK1%,,,\\i386" N, 1},
        {"1=%SOURCEDISK1%,,,/i386" N, 1},
        {"1=%SOURCEDISK1%,,,\\\\i386" N, 0},
        {"1=%SOURCEDISK1%,,,\\\\server\\share" N, 0},
        {"1=%SOURCEDISK1%,,,\\..\\x" N, 0},
        {"1=%SOURCEDISK1%,,,C:\\i386" N, 0}
    };
    unsigned char b[1536];
    size_t i, j;
    Fs fs;
    image(b, 0, "NDIS.SYS", modern, COUNT(modern), 0);
    for (i = 0; i < COUNT(systems); ++i) {
        for (j = 0; j < COUNT(cases); ++j) {
            const char *converted, *diagnostics;
            int code;
            route_b_4965_fixture(&fs, cases[j].rows);
            item(&fs, "/in/i386", NULL, 0);
            item(&fs, "/in/i386/netw5v32.sys", b, sizeof(b));
            code = choose_run(&fs, systems[i], route_b_4965_id, 1);
            converted = inf(&fs);
            diagnostics = report(&fs);
            if (cases[j].accepted) {
                /* Route B still reports the NDIS 6 option requirement. */
                CHECK("P3 route B accepts a disk-root path without a P3 refusal",
                      code == 3 &&
                      strstr(diagnostics, "I8 WinWDM option required: ndis.sys!NdisMRegisterMiniportDriver") &&
                      !strstr(diagnostics, "P3 refused source path"));
                CHECK("P3 route B adds the hook and DeviceVxDs",
                      strstr(converted, ROUTE_B_HOOK) &&
                      strstr(converted, "HKR,,DeviceVxDs,,netw5v32.sys" N));
                same(&fs, "/out/i386/netw5v32.sys", b, sizeof(b),
                     "P3 route B copies the disk-root image unchanged");
            } else {
                CHECK("P3 route B reports the refused source path",
                      strstr(diagnostics, "P3 refused source path: netw5v32.sys"));
                CHECK("P3 route B writes no hook or image for a refused path",
                      *converted && !strstr(converted, ROUTE_B_HOOK) &&
                      !find(&fs, "/out/i386/netw5v32.sys"));
            }
            clear(&fs);
        }
    }
}

/* S10: the shape of Realtek's Windows 7 USB Ethernet package 7.61.20
 * (rtump62x86sta.INF, UTF-16, decorated models, the RTL8157 lines commented
 * out): naming a commented-out device enables only its line; the output is
 * the one the same INF gives with the line enabled by hand. */
#define RTUMP_HEAD \
    "[Version]" N "Signature   = \"$Windows NT$\"" N "Class       = Net" N \
    "ClassGUID   = {4d36e972-e325-11ce-bfc1-08002be10318}" N "Provider    = %Realtek%" N \
    "[Manufacturer]" N "%Realtek%   = Realtek, NTx86.6.1, NTamd64.6.1" N \
    ";%Elecom%    = Elecom, NTx86.6.1, NTamd64.6.1" N \
    "[Realtek.NTx86.6.1]" N \
    "%RTL8153X.DeviceDesc% = RTL8153Xx86.ndi,USB\\VID_0BDA&PID_8153" N
#define RTUMP_TAIL \
    "%RTL815X.DeviceDesc% = RTL815Xx86.ndi,USB\\VID_0BDA&PID_815A" N \
    "[Realtek.NTamd64.6.1]" N \
    ";%RTL8157X.DeviceDesc% = RTL8157Xx64.ndi,USB\\VID_0BDA&PID_8157" N \
    ";%RTL8157X.DeviceDesc% = RTL8157Xx64.ndi,USB\\VID_0BDA&PID_5157" N \
    "[NotModels]" N ";Ignored = RTL8157Xx86.ndi,USB\\VID_0BDA&PID_9157" N \
    "[RTL8153Xx86.ndi.NT]" N "AddReg = Common.reg" N "CopyFiles = Drv.Files" N \
    "[RTL8153Xx86.ndi.NT.Services]" N "AddService = rtump, 2, Svc" N \
    "[RTL8157Xx86.ndi.NT]" N "AddReg = Common.reg, RTL8157.reg" N "CopyFiles = Drv.Files" N \
    "[RTL8157Xx86.ndi.NT.Services]" N "AddService = rtump, 2, Svc" N \
    "[RTL815Xx86.ndi.NT]" N "AddReg = Common.reg" N "CopyFiles = Drv.Files" N \
    "[RTL8157Xx64.ndi.NT]" N "AddReg = Common.reg, RTL8157.reg" N "CopyFiles = Drv.Files" N \
    "[RTL8157Xx64.ndi.NT.Services]" N "AddService = rtump, 2, Svc" N \
    "[RTL815Xx86.ndi.NT.Services]" N "AddService = rtump, 2, Svc" N \
    "[Svc]" N "ServiceType = 1" N "StartType = 3" N "ErrorControl = 1" N \
    "ServiceBinary = %12%\\rtump62x86.sys" N \
    "[Common.reg]" N "HKR, Ndi, Service, 0, \"rtump\"" N \
    "[RTL8157.reg]" N "HKR,, ChipType, 0, \"8157\"" N \
    "[Drv.Files]" N "rtump62x86.sys,,,2" N \
    "[DestinationDirs]" N "Drv.Files = 12" N \
    "[SourceDisksNames]" N "1 = %DiskId%,,," N "[SourceDisksFiles]" N "rtump62x86.sys = 1" N \
    "[Strings]" N "Realtek = \"Realtek\"" N "DiskId = \"Disk\"" N \
    "RTL8153X.DeviceDesc = \"Realtek USB GbE Family Controller\"" N \
    "RTL8157X.DeviceDesc = \"Realtek(R) USB 5GbE Family Controller\"" N \
    "RTL815X.DeviceDesc = \"Realtek USB 5GbE Controller\"" N

static void commented_models(void)
{
    static const char *const systems[] = {"me", "w98se", "xp", "w2k"};
    static const char *const id[] = {"/device:usb\\vid_0bda&pid_8157"};
    static const char *const key[] = {"/model:dev.inf|Realtek.NTx86.6.1|11"};
    static const char *const other[] = {"/device:USB\\VID_0BDA&PID_9157"};
    static const char *const live[] = {"/device:USB\\VID_0BDA&PID_8153"};
    const char original[] = RTUMP_HEAD
        ";%RTL8157X.DeviceDesc% = RTL8157Xx86.ndi,USB\\VID_0BDA&PID_8157" N
        "  ;%RTL8157X.DeviceDesc% = RTL8157Xx86.ndi,USB\\VID_0BDA&PID_A157 ; second" N RTUMP_TAIL;
    const char edited[] = RTUMP_HEAD
        "%RTL8157X.DeviceDesc% = RTL8157Xx86.ndi,USB\\VID_0BDA&PID_8157" N
        "  ;%RTL8157X.DeviceDesc% = RTL8157Xx86.ndi,USB\\VID_0BDA&PID_A157 ; second" N RTUMP_TAIL;
    const char twice[] = RTUMP_HEAD
        ";%RTL8157X.DeviceDesc% = RTL8157Xx86.ndi,USB\\VID_0BDA&PID_8153" N RTUMP_TAIL;
    char *want;
    size_t i, n;
    Fs fs;
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        utf16(&fs, "/in/dev.inf", edited);
        string_file(&fs, "/in/rtump62x86.sys", "image");
        CHECK(systems[i], choose_run(&fs, systems[i], id, 1) != 2);
        n = find(&fs, "/out/dev.inf") ? find(&fs, "/out/dev.inf")->size : 0;
        want = malloc(n + 1);
        if (!want)
            abort();
        memcpy(want, inf(&fs), n);
        clear(&fs);
        setup(&fs);
        utf16(&fs, "/in/dev.inf", original);
        string_file(&fs, "/in/rtump62x86.sys", "image");
        CHECK("S10 a device named only on a commented-out model line converts",
              choose_run(&fs, systems[i], id, 1) != 2);
        same(&fs, "/out/dev.inf", want, n, "S10 the output is the hand-enabled INF's");
        CHECK("S10 the report names the enabled line once",
              occurrences(report(&fs), "S10 model line enabled from a comment for the chosen device: "
                          "dev.inf [Realtek.NTx86.6.1] line 11: "
                          "%RTL8157X.DeviceDesc% = RTL8157Xx86.ndi,USB\\VID_0BDA&PID_8157" N) == 1 &&
              occurrences(report(&fs), "S10 model line enabled") == 1 &&
              !strstr(inf(&fs), "PID_A157") && !strstr(inf(&fs), "PID_8153"));
        CHECK("S10 the vendor INF is not touched",
              find(&fs, "/in/dev.inf")->size == 2 + 2 * strlen(original) &&
              find(&fs, "/in/dev.inf")->data[2 + 2 * strlen(RTUMP_HEAD)] == ';');
        free(want);
        clear(&fs);
    }
    setup(&fs);
    utf16(&fs, "/in/dev.inf", original);
    string_file(&fs, "/in/rtump62x86.sys", "image");
    CHECK("S10 the window's /model key enables the listed commented line",
          choose_run(&fs, "me", key, 1) != 2 && strstr(inf(&fs), "PID_8157") &&
          strstr(report(&fs), "S10 model line enabled"));
    clear(&fs);
    setup(&fs);
    utf16(&fs, "/in/dev.inf", original);
    string_file(&fs, "/in/rtump62x86.sys", "image");
    CHECK("S10 a commented line outside a models section is not enabled",
          choose_run(&fs, "me", other, 1) == 2 && !find(&fs, "/out/dev.inf"));
    clear(&fs);
    setup(&fs);
    utf16(&fs, "/in/dev.inf", twice);
    string_file(&fs, "/in/rtump62x86.sys", "image");
    CHECK("S10 an ID a live line carries leaves the commented line alone",
          choose_run(&fs, "me", live, 1) != 2 && !strstr(report(&fs), "S10") &&
          strstr(inf(&fs), "RTL8153Xx86.ndi") && !strstr(inf(&fs), "RTL8157Xx86.ndi"));
    clear(&fs);
    setup(&fs);
    utf16(&fs, "/in/dev.inf", original);
    string_file(&fs, "/in/rtump62x86.sys", "image");
    {
        const char *list[] = {"infconvc", "/in", "/os", "me", "/devices"};
        CHECK("S10 /devices lists the commented-out rows, marked",
              run(&fs, NULL, NULL, COUNT(list), list) == 0 &&
              strstr(fs.console, "dev.inf\tUSB\\VID_0BDA&PID_8157\tRTL8157Xx86.ndi.NT\t"
                                 "Realtek(R) USB 5GbE Family Controller" INFCONV_COMMENTED_ROW
                                 "\t\tRealtek.NTx86.6.1\t11" N) &&
              strstr(fs.console, "PID_A157") && !strstr(fs.console, "PID_9157") &&
              occurrences(fs.console, INFCONV_COMMENTED_ROW) == 2 &&
              strstr(fs.console, "PID_8153\tRTL8153Xx86.ndi.NT\tRealtek USB GbE Family Controller\t"));
    }
    clear(&fs);
    setup(&fs);
    utf16(&fs, "/in/dev.inf", original);
    string_file(&fs, "/in/rtump62x86.sys", "image");
    {
        static const char *const xp64[] = {"infconvc", "/in", "/os", "xp", "/arch", "x64", "/out", "/out",
                                           "/device:usb\\vid_0bda&pid_8157"};
        static const char *const list64[] = {"infconvc", "/in", "/os", "xp", "/arch", "x64", "/devices"};
        static const char *const list86[] = {"infconvc", "/in", "/os", "xp", "/arch", "x86", "/devices"};
        CHECK("S10 x64: the amd64 line is enabled though the x86 line carries the same ID commented",
              run(&fs, NULL, NULL, COUNT(xp64), xp64) != 2 &&
              strstr(inf(&fs), "RTL8157Xx64.ndi,USB\\VID_0BDA&PID_8157") &&
              occurrences(report(&fs), "S10 model line enabled") == 1 &&
              strstr(report(&fs), "S10 model line enabled from a comment for the chosen device: "
                                  "dev.inf [Realtek.NTamd64.6.1] line "));
        clear(&fs);
        setup(&fs);
        utf16(&fs, "/in/dev.inf", original);
        string_file(&fs, "/in/rtump62x86.sys", "image");
        CHECK("S10 x64 /devices lists the amd64 rows, marked",
              run(&fs, NULL, NULL, COUNT(list64), list64) == 0 &&
              strstr(fs.console, "USB\\VID_0BDA&PID_8157\tRTL8157Xx64.ndi.NT\t") &&
              strstr(fs.console, "USB\\VID_0BDA&PID_5157\tRTL8157Xx64.ndi.NT\t") &&
              occurrences(fs.console, INFCONV_COMMENTED_ROW) == 2);
        clear(&fs);
        setup(&fs);
        utf16(&fs, "/in/dev.inf", original);
        string_file(&fs, "/in/rtump62x86.sys", "image");
        CHECK("S10 a commented line in a decorated section not of the target is not listed",
              run(&fs, NULL, NULL, COUNT(list86), list86) == 0 && !strstr(fs.console, "PID_5157") &&
              strstr(fs.console, "USB\\VID_0BDA&PID_8157\tRTL8157Xx86.ndi.NT\t"));
        clear(&fs);
    }
    {
        static const char *const missing[] = {"/device:USB\\VID_0BDA&PID_7157"};
        static const char *const second[] = {"/device:USB\\COMPAT_6157"};
        const char extra[] = RTUMP_HEAD
            ";%RTL8157X.DeviceDesc% = Missing.ndi,USB\\VID_0BDA&PID_7157" N
            ";%RTL8157X.DeviceDesc% = RTL8157Xx86.ndi,USB\\VID_0BDA&PID_6157,USB\\COMPAT_6157" N RTUMP_TAIL;
        const char *list[] = {"infconvc", "/in", "/os", "me", "/devices"};
        setup(&fs);
        utf16(&fs, "/in/dev.inf", extra);
        string_file(&fs, "/in/rtump62x86.sys", "image");
        CHECK("S10 a commented line with no install section is refused and not reported",
              choose_run(&fs, "me", missing, 1) == 2 && !find(&fs, "/out/dev.inf") &&
              !strstr(fs.console, "S10"));
        clear(&fs);
        setup(&fs);
        utf16(&fs, "/in/dev.inf", extra);
        string_file(&fs, "/in/rtump62x86.sys", "image");
        CHECK("S10 /devices does not list a commented line with no install section",
              run(&fs, NULL, NULL, COUNT(list), list) == 0 && !strstr(fs.console, "PID_7157") &&
              strstr(fs.console, "PID_6157"));
        clear(&fs);
        setup(&fs);
        utf16(&fs, "/in/dev.inf", extra);
        string_file(&fs, "/in/rtump62x86.sys", "image");
        CHECK("S10 a commented line chosen by its compatible ID is enabled",
              choose_run(&fs, "me", second, 1) != 2 &&
              strstr(inf(&fs), "RTL8157Xx86.ndi,USB\\VID_0BDA&PID_6157,USB\\COMPAT_6157") &&
              occurrences(report(&fs), "S10 model line enabled") == 1);
        clear(&fs);
    }
    setup(&fs);
    utf16(&fs, "/in/dev.inf", original);
    string_file(&fs, "/in/rtump62x86.sys", "image");
    CHECK("S10 with no device chosen the INF converts as before",
          target(&fs, "me", "x86") != 2 && !strstr(inf(&fs), "PID_8157") &&
          !strstr(report(&fs), "S10"));
    clear(&fs);
}

static void long_section_before_commented_model(void)
{
    const char *args[] = {"infconvc", "/in", "/os", "xp", "/devices"};
    char long_name[301], source[768];
    Fs fs;
    /* The first header exceeds enable_commented's 256-byte name buffer. */
    memset(long_name, 'x', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = 0;
    sprintf(source, "[Version]" N "Signature = \"$Windows NT$\"" N
            "[Manufacturer]" N "Vendor = Models" N
            "[%s]" N ";Ignored = Install,USB\\VID_0002" N
            "[ Models ]" N ";Device = Install,USB\\VID_0001" N "[Install]" N,
            long_name);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", source);
    CHECK("S10 a long section preceding Models is handled",
          run(&fs, NULL, NULL, COUNT(args), args) == 0 &&
          !strstr(fs.console, "VID_0002"));
    CHECK("S10 the following normal section still matches Models",
          strstr(fs.console, "USB\\VID_0001\tInstall\tDevice" INFCONV_COMMENTED_ROW));
    clear(&fs);
}

/* W25 (record 0148): an NT-form NDIS 5 miniport on 98 SE and Me gets the
 * route B hook with WKN51R.SYS's package value, in a vendor 9x install
 * section kept as written and in W9's loader section alike. */
static void image_nt_form(unsigned char *b, const char *const *ndis, size_t n,
                          const char *const *kernel, size_t k)
{
    size_t i, pos = 0x4a0;
    image(b, 0, "ndis.sys", ndis, n, 0);
    put32(b + 0x98 + 96 + 12, 60);
    put32(b + 0x214 + 12, 0x1068);
    put32(b + 0x214 + 16, 0x10c0);
    strcpy((char *)b + 0x268, "ntoskrnl.exe");
    for (i = 0; i < k; ++i) {
        put32(b + 0x2c0 + 4 * i, (unsigned long)(pos - 0x200 + 0x1000));
        strcpy((char *)b + pos + 2, kernel[i]);
        pos += strlen(kernel[i]) + 3;
    }
}

#define KEPT_9X "[Version]" N "Signature=\"$Chicago$\"" N "Class=Net" N \
    "[Manufacturer]" N "Vendor=Models" N "[Models]" N "Device=Install,PCI\\VEN_0001" N

static void kept_fixture(Fs *fs, const char *install, const char *extra,
                         const unsigned char *bytes, size_t length)
{
    char source[2048];
    setup(fs);
    sprintf(source, KEPT_9X "[Install]" N "%s" "[Bind]" N "HKR,,DevLoader,0,\"*ndis\"" N
            "HKR,,DeviceVxDs,0,\"vendor.sys\"" N "HKR,Ndi,DeviceID,0,\"PCI\\VEN_0001\"" N
            "[Files]" N "vendor.sys" N "[DestinationDirs]" N "Files=11" N "%s", install, extra);
    string_file(fs, "/in/dev.inf", source);
    item(fs, "/in/vendor.sys", bytes, length);
}

static void ndis5_9x(void)
{
    static const char *const systems[] = {"w98se", "me", "w95", "w98", "w2k"};
    static const char *const nt_form[] = {"NdisMRegisterMiniport", "NdisAllocateBuffer"};
    static const char *const native_form[] = {"NdisMRegisterMiniport", "NdisAllocateBuffer", "NdisFreeBuffer"};
    static const char *const alloc_only[] = {"NdisMRegisterMiniport", "NdisAllocateBuffer"};
    static const char *const ordinal[] = {"NdisMRegisterMiniport", "NdisAllocateBuffer", "#17"};
    static const char *const io_free[] = {"IoFreeMdl"};
    static const char *const kernel_other[] = {"KeInitializeEvent"};
    static const char *const install = "AddReg=Bind" N "CopyFiles=Files" N;
    unsigned char b[1536], other[1536];
    char hash[128], other_hash[100];
    const char *converted, *added;
    size_t i;
    Fs fs;

    image_nt_form(b, nt_form, COUNT(nt_form), io_free, COUNT(io_free));
    adoption_digest(b, sizeof(b), other_hash);
    sprintf(hash, "HKR,Ndi,WkN51Adopt,,\"%s", other_hash + strlen(ROUTE_B_SHA));
    for (i = 0; i < COUNT(systems); ++i) {
        kept_fixture(&fs, install, "", b, sizeof(b));
        CHECK(systems[i], target(&fs, systems[i], "x86") != 2);
        converted = inf(&fs);
        added = strstr(section_of(converted, "Install"), "AddReg = Bind,");
        if (added) {
            char name[32];
            added = sscanf(added, "AddReg = Bind,%31[A-Za-z0-9_]", name) == 1 ?
                    section_of(converted, name) : "";
        } else
            added = "";
        CHECK("W25 hook on a kept 9x section on 98 SE and Me only",
              occurrences(converted, ROUTE_B_HOOK) == (i < 2) &&
              occurrences(converted, hash) == (i < 2) && !strstr(converted, "WkN6Adopt,,"));
        if (i < 2) {
            CHECK("W25 the hook's section is on the kept section's AddReg line",
                  strstr(added, ROUTE_B_HOOK) && strstr(added, hash));
            CHECK("W25 the vendor binding and image stay as written",
                  strstr(converted, "HKR,,DeviceVxDs,0,\"vendor.sys\"") &&
                  find(&fs, "/out/vendor.sys") &&
                  !memcmp(find(&fs, "/out/vendor.sys")->data, b, sizeof(b)) &&
                  strstr(report(&fs), "W25 [Install]"));
        }
        clear(&fs);
    }

    /* The native form, a kernel without IoFreeMdl, and NDIS 6: as before. */
    image_nt_form(other, native_form, COUNT(native_form), kernel_other, COUNT(kernel_other));
    kept_fixture(&fs, install, "", other, sizeof(other));
    CHECK("W25 a native-form miniport stays as written",
          target(&fs, "w98se", "x86") != 2 && !strstr(inf(&fs), "NdiInstaller") &&
          !strstr(report(&fs), "W25"));
    clear(&fs);
    image_nt_form(other, alloc_only, COUNT(alloc_only), kernel_other, COUNT(kernel_other));
    kept_fixture(&fs, install, "", other, sizeof(other));
    CHECK("W25 a form the imports leave open stays as written, with a warning",
          target(&fs, "me", "x86") != 2 && !strstr(inf(&fs), "NdiInstaller") &&
          strstr(report(&fs), "W25 the NDIS 5 miniport's buffer form cannot be told"));
    clear(&fs);

    /* W9's loader section: an NT install section converted for 98 SE. */
    adoption_fixture(&fs, "legacy.sys", "", b, sizeof(b));
    CHECK("W25 W9's loader section carries the NDIS 5 package value",
          target(&fs, "w98se", "x86") != 2 &&
          strstr(adoption_reg(inf(&fs), "Install"), ROUTE_B_HOOK) &&
          strstr(adoption_reg(inf(&fs), "Install"), hash) &&
          strstr(inf(&fs), "HKR,,DeviceVxDs,,legacy.sys" N) && !strstr(inf(&fs), "WkN6Adopt,,"));
    clear(&fs);

    for (i = 0; i < 2; ++i) {
        char input[1024];
        static const char fixture[] = NET_DRIVER
            "CopyFiles=ATHER.CopyFiles.nt,DEFAULTDESTDIRS" N
            "DelFiles=ATHER.DelIniFiles" N
            "[Install.NT.Services]" N "AddService=NetSvc,2,Service" N
            "[Service]" N "ServiceBinary=%%12%%\\legacy.sys" N
            "[ATHER.CopyFiles.nt]" N "legacy.sys" N
            "[DestinationDirs]" N "ATHER.CopyFiles.nt=12" N
            "[ATHER.DelIniFiles]" N "%s" N;

        sprintf(input, fixture, "stale.ini");
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        item(&fs, "/in/legacy.sys", b, sizeof(b));
        CHECK("W25 adopts with stray DEFAULTDESTDIRS and an INI delete list",
              target(&fs, systems[i], "x86") != 2 &&
              strstr(adoption_reg(inf(&fs), "Install"), ROUTE_B_HOOK) &&
              strstr(adoption_reg(inf(&fs), "Install"), hash) &&
              find(&fs, "/out/legacy.sys"));
        clear(&fs);

        sprintf(input, fixture, "legacy.sys");
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        item(&fs, "/in/legacy.sys", b, sizeof(b));
        CHECK("W25 refuses a delete list naming the selected miniport",
              target(&fs, systems[i], "x86") == 2 && !find(&fs, "/out/dev.inf") &&
              strstr(fs.console, "NDIS 5 cannot resolve one service image and loader destination"));
        clear(&fs);
    }

    /* Refusals: nothing is written. */
    image_nt_form(other, ordinal, COUNT(ordinal), io_free, COUNT(io_free));
    kept_fixture(&fs, install, "", other, sizeof(other));
    CHECK("W25 refuses an NT-form miniport importing NDIS by ordinal",
          target(&fs, "w98se", "x86") == 2 && !find(&fs, "/out/dev.inf") &&
          strstr(fs.console, "NDIS 5 image does not meet"));
    clear(&fs);
    adoption_fixture(&fs, "legacy.sys", "", other, sizeof(other));
    CHECK("W25 refuses it on W9's loader section too",
          target(&fs, "me", "x86") == 2 && strstr(fs.console, "NDIS 5 image does not meet"));
    clear(&fs);
    image_nt_form(other, nt_form, COUNT(nt_form), io_free, COUNT(io_free));
    put32(other + 0x98 + 96 + 13 * 8, 0x1200);
    put32(other + 0x98 + 96 + 13 * 8 + 4, 32);
    other[0x400] = 1;
    kept_fixture(&fs, install, "", other, sizeof(other));
    CHECK("W25 refuses an NT-form miniport with delay imports",
          target(&fs, "me", "x86") == 2 && !find(&fs, "/out/dev.inf") &&
          strstr(fs.console, "NDIS 5 image does not meet"));
    clear(&fs);
    kept_fixture(&fs, "AddReg=Bind,Hook" N "CopyFiles=Files" N,
                 "[Hook]" N "HKR,Ndi,NdiInstaller,,other.dll" N, b, sizeof(b));
    CHECK("W25 refuses a vendor NdiInstaller",
          target(&fs, "w98se", "x86") == 2 && strstr(fs.console, "conflict"));
    clear(&fs);
    kept_fixture(&fs, "AddReg=Bind" N "CopyFiles=Files,More" N,
                 "[More]" N "vendor.sys,copy.sys" N, b, sizeof(b));
    item(&fs, "/in/copy.sys", b, sizeof(b));
    CHECK("W25 refuses two copies of the miniport",
          target(&fs, "me", "x86") == 2 && strstr(fs.console, "one miniport image"));
    clear(&fs);

    /* A binding that is not one leaf is left as written. */
    kept_fixture(&fs, "AddReg=Bind,Two" N "CopyFiles=Files" N,
                 "[Two]" N "HKR,,NTMPDriver,0,\"other.sys\"" N, b, sizeof(b));
    CHECK("W25 leaves a section with two bound leaves as written",
          target(&fs, "w98se", "x86") != 2 && !strstr(inf(&fs), "NdiInstaller"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", KEPT_9X "[Install]" N "AddReg=Bind" N "CopyFiles=Files" N
                "[Bind]" N "HKR,,DeviceVxDs,0,\"vendor.sys\"" N "[Files]" N "vendor.sys" N
                "[DestinationDirs]" N "Files=11" N);
    item(&fs, "/in/vendor.sys", b, sizeof(b));
    CHECK("W25 leaves a section that names no NDIS loader as written",
          target(&fs, "w98se", "x86") != 2 && !strstr(inf(&fs), "NdiInstaller"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", KEPT_9X "[Install]" N "AddReg=Bind" N "CopyFiles=Files" N
                "[Bind]" N "HKR,,DevLoader,0,\"*ndis\"" N "HKR,,NTMPDriver,0,\"vendor.sys\"" N
                "[Files]" N "vendor.sys" N "[DestinationDirs]" N "Files=11" N);
    item(&fs, "/in/vendor.sys", b, sizeof(b));
    CHECK("W25 leaves a section whose binding writes no DeviceVxDs as written",
          target(&fs, "w98se", "x86") != 2 && !strstr(inf(&fs), "NdiInstaller"));
    clear(&fs);
    kept_fixture(&fs, "AddReg=Bind,Both" N "CopyFiles=Files" N,
                 "[Both]" N "HKR,,NTMPDriver,0,\"vendor.sys\"" N, b, sizeof(b));
    CHECK("W25 hooks a section whose binding writes the leaf to DeviceVxDs and NTMPDriver",
          target(&fs, "w98se", "x86") != 2 && strstr(inf(&fs), "NdiInstaller"));
    clear(&fs);
}

int main(void)
{
    reading();
    selection();
    exclude_from_select();
    exact_rewrite();
    rewriting();
    package();
    package_disk_paths();
    raw_ndis_imports();
    firmware_alias();
    imports();
    debug_log();
    cli();
    encodings();
    strings_sections();
    unicode_mode();
    added_rules();
    containment();
    needs_probe();
    ascii_names();
    needs_copylist();
    report_inside_input();
    report_folder_held();
    names_9x();
    large_9x();
    names_written_9x();
    items_9x();
    sections_me();
    models_as_install();
    names_quoted_9x();
    names_exhausted_9x();
    many_keys_9x();
    long_lines_9x();
    long_lines_more_9x();
    added_names_9x();
    emitted_9x();
    large_input();
    devices_chosen();
    devices_cli();
    output_kept();
    devices_keys();
    devices_large_9x();
    wireless_9x();
    registration_51();
    ndis51_override_imports();
    adoption_9x();
    ndis6_setupx_limits();
    virtual_wifi_9x();
    names_83_9x();
    names_83_review();
    w23_registry();
    wkn6_loader_copies();
    wkn6_loader_refusals();
    wkn6_installed_loader();
    wkn6_loader_cache();
    wkn6_binding();
    wkn6_repeated_event();
    wkn6_vendor_shapes();
    wkn6_source_precedence();
    wkn6_x64();
    wkn6_served();
    renamed_vendor_sections();
    renamed_win_install();
    empty_and_page_lists_9x();
    route_b_4965_9x();
    route_b_disk_root_9x();
    commented_models();
    long_section_before_commented_model();
    ndis5_9x();
    printf("INF converter: %u checks, %u failures\n", checks, errors);
    return errors != 0;
}
