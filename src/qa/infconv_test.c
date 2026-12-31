/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "infconv/infconv_core.h"
#include "../rt/rtsha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <time.h>
/* HOSTCTL's own reader, for what of a converted INF reaches the host. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "hostctl_inf.h"
#pragma GCC diagnostic pop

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

typedef struct {
    Item files[256];
    size_t count;
    char console[16384];
    size_t console_n;
    const char *system;
    int x64;
    unsigned long build;
    int system_calls, export_calls, write_limit, details, cyrillic;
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

static void release(void *ctx, const unsigned char *p)
{
    (void)ctx;
    (void)p;
}

static int write_file(void *ctx, const char *path, const void *p, size_t n)
{
    Fs *fs = ctx;
    size_t length = strlen(path);
    /* The limit stands for a failing disk under the package, not the log. */
    int log = length >= 11 && !strcmp(path + length - 11, "INFCONV.LOG");
    char buf[512];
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

/* A 9x driver names its filters in the install section's .HW sibling; 9x
 * reads it, so it is kept. */
static void hw_filters_9x(void)
{
    const char input[] =
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=USB" N "[Manufacturer]" N
        "Vendor=Models" N "[Models]" N "Bus = I,USB\\OK" N
        "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "enum.sys=1" N
        "[DestinationDirs]" N "DefaultDestDir=11" N "[Files]" N "enum.sys" N
        "[I]" N "AddReg=Sw" N "CopyFiles=Files" N "[I.HW]" N "AddReg=Filters" N
        "[Sw]" N "HKR,,NTMPDriver,,bus.sys" N
        "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"enum.sys\"" N;
    /* A name that only looks decorated for NT. */
    const char dotted[] =
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=USB" N "[Manufacturer]" N
        "Vendor=Models" N "[Models]" N "Bus = I.NTBridge,USB\\OK" N
        "[I.NTBridge]" N "AddReg=Sw" N "[I.NTBridge.HW]" N "AddReg=Filters" N
        "[Sw]" N "HKR,,NTMPDriver,,bus.sys" N
        "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"enum.sys\"" N;
    const char *const systems[] = {"w95", "w98se", "me"};
    Fs fs;
    size_t i;

    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=USB" N "[Manufacturer]" N
        "Vendor=Models" N "[Models]" N "Bus = I,USB\\OK" N
        "[I]" N "AddReg=Sw" N "[I.HW]" N "AddReg=Filters" N
        "[Sw]" N "HKR,,NTMPDriver,,bus.sys" N
        "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"serenum\"" N "HKR,,Other,,1" N);
    target(&fs, "w95", "x86");
    CHECK("a filter named by service is not registered on 9x",
          !strstr(inf(&fs), "serenum") && strstr(inf(&fs), "HKR,,Other,,1") &&
          strstr(report(&fs), "W8 filter not registered, it names a service: serenum"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=USB" N "[Manufacturer]" N
        "Vendor=Models" N "[Models]" N "Bus = I,USB\\OK" N
        "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "enum.sys=1" N
        "[DestinationDirs]" N "DefaultDestDir=11" N "[Files]" N "enum.sys" N
        "[I]" N "AddReg=Sw" N "CopyFiles=Files" N "[I.HW]" N "AddReg=Filters" N
        "[Sw]" N "HKR,,NTMPDriver,,bus.sys" N
        "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"serenum\",\"enum.sys\"" N
        "HKR,,\"LowerFilters\",0x00000001,65,6e,75,6d,2e,73,79,73,00" N);
    string_file(&fs, "/in/enum.sys", "e");
    target(&fs, "w95", "x86");
    CHECK("a mixed list keeps its files, and bytes stand",
          strstr(inf(&fs), "HKR,,UpperFilters,0x00010000,\"enum.sys\"" N) && !strstr(inf(&fs), "serenum") &&
          strstr(inf(&fs), "65,6e,75,6d,2e,73,79,73,00"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", dotted);
    target(&fs, "w98se", "x86");
    CHECK("a dotted base keeps its .HW", strstr(inf(&fs), "[I.NTBridge.HW]" N "AddReg=Filters" N));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=USB" N "[Manufacturer]" N
        "Vendor=Models" N "[Models]" N "Bus = D.NT.Tools,USB\\OK" N
        "[D.NT.Tools.Win]" N "AddReg=Sw" N "[D.NT.Tools.Win.HW]" N "AddReg=Filters" N
        "[Sw]" N "HKR,,NTMPDriver,,bus.sys" N
        "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"enum.sys\"" N);
    target(&fs, "w98se", "x86");
    CHECK("a base that holds .NT keeps its .HW", strstr(inf(&fs), "[D.NT.Tools.Win.HW]" N "AddReg=Filters" N));
    clear(&fs);
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        string_file(&fs, "/in/enum.sys", "e");
        target(&fs, systems[i], "x86");
        CHECK("9x .HW filters kept",
              strstr(inf(&fs), "[I.HW]" N "AddReg=Filters" N) &&
              strstr(inf(&fs), "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"enum.sys\"" N));
        clear(&fs);
    }
}

/* Windows 95 loads no device whose filter is not there: a filter named by its
 * file stays there only where the device's own section copies it. */
static void copied_filters_95(void)
{
    static const char other[] = "W8 filter not registered, the install section does not copy its file: ";
    static const char differs[] = "W8 filter not registered, not every device of the INF that shares the list copies "
        "this file (convert one device at a time): ";
    static const struct {
        const char *copy_one, *copy_two, *hw_two, *folder;
        int kept, differ;
    } cases[] = {
        {"CopyFiles=Own,Gone" N, "CopyFiles=Own,Gone" N, "AddReg=Filters" N, "11", 1, 0},
        {"CopyFiles=@own.sys,@filterlong.sys" N, "", "", "11", 1, 0},
        {"CopyFiles=Own" N, "CopyFiles=Own" N, "AddReg=Filters" N, "11", 0, 0},
        {"CopyFiles=Own" N, "CopyFiles=Gone" N, "", "11", 0, 0},                    /* a copy of another device */
        {"CopyFiles=Own,Gone" N, "CopyFiles=Own" N, "AddReg=Filters" N, "11", 0, 1},
        {"CopyFiles=Own" N, "CopyFiles=Own,Gone" N, "AddReg=Filters" N, "11", 0, 1},
        {"CopyFiles=Own,Gone" N, "CopyFiles=Own,Else" N, "AddReg=Filters" N, "11", 0, 1},   /* another file under its name */
        {"CopyFiles=Own,Gone" N, "CopyFiles=Own" N, "AddReg=Rest" N, "11", 1, 0},
        {"CopyFiles=Own,Gone" N, "CopyFiles=Own,Gone" N, "", "17", 0, 0},           /* the INF folder: no loader looks there */
        {"CopyFiles=Own" N "AddReg=Filters" N, "", "", "11", 0, 0}
    };
    const char *const systems[] = {"w95", "w98se", "me"};
    char text[2048], want[160];
    size_t i, k;
    Fs fs;
    for (i = 0; i < COUNT(cases); ++i)
        for (k = 0; k < COUNT(systems); ++k) {
            int kept = k || cases[i].kept;
            setup(&fs);
            sprintf(text,
                "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=USB" N "[Manufacturer]" N
                "Vendor=Models" N "[Models]" N "One = I,USB\\ONE" N "Two = J,USB\\TWO" N
                "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "own.sys=1" N "filterlong.sys=1" N "else.sys=1" N
                "[Else]" N "filterlong.sys,else.sys" N "[DestinationDirs]" N "DefaultDestDir=11" N "Gone=%s" N
                "[I]" N "%s" "[I.HW]" N "AddReg=Filters" N "[J]" N "%s" "[J.HW]" N "%s"
                "[Own]" N "own.sys" N "[Gone]" N "filterlong.sys" N "[Rest]" N "HKR,,Rest,,1" N
                "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"own.sys\",\"filterlong.sys\"" N
                /* "filterlong.sys" and two NULs */
                "HKR,,\"LowerFilters\",0x00000001,66,69,6c,74,65,72,6c,6f,6e,67,2e,73,79,73,00,00" N
                "HKR,,Setting,,7" N,
                cases[i].folder, cases[i].copy_one, cases[i].copy_two, cases[i].hw_two);
            string_file(&fs, "/in/dev.inf", text);
            string_file(&fs, "/in/own.sys", "o");
            string_file(&fs, "/in/filterlong.sys", "f");
            string_file(&fs, "/in/else.sys", "e");
            target(&fs, systems[k], "x86");
            CHECK("a filter's file that the device does not copy stays out on 95 only",
                  !!strstr(inf(&fs), "\"own.sys\",\"FILTERLO.SYS\"" N) == kept &&
                  !!strstr(inf(&fs), "LowerFilters") == kept);
            CHECK("the rest of the list and of the section stands",
                  strstr(inf(&fs), "UpperFilters,0x00010000,\"own.sys\"") && strstr(inf(&fs), "HKR,,Setting,,7" N));
            sprintf(want, "%sfilterlong.sys", other);
            CHECK("the report says that the section does not copy it",
                  !!strstr(report(&fs), want) == (!kept && !cases[i].differ));
            sprintf(want, "%sfilterlong.sys", differs);
            CHECK("or that the devices of one list differ",
                  !!strstr(report(&fs), want) == (!kept && cases[i].differ) && !strstr(report(&fs), "own.sys\nW8 filter"));
            clear(&fs);
        }
}

/* NT's INFs name a filter by its service, in the .HW sibling of a section
 * decorated for NT: 9x gets the file that service names, where the package
 * copies it. */
static void nt_filters_9x(void)
{
    const char input[] =
        "[Version]" N "Signature=\"$WINDOWS NT$\"" N "Class=USB" N "[Manufacturer]" N
        "Vendor=Models" N "[Models]" N "Bus = I,USB\\OK" N
        "[SourceDisksNames]" N "1=\"Disk\"" N
        "[SourceDisksFiles]" N "bus.sys=1" N "devupper.sys=1" N "devicelower.sys=1" N "loose.sys=1" N
        "[DestinationDirs]" N "DefaultDestDir=12" N
        "[I.NT]" N "CopyFiles=Files" N "[Files]" N "bus.sys" N "devupper.sys" N "devicelower.sys" N
        "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=upper,,UpperS" N "AddService=lower,,LowerS" N
        "AddService=loose,,LooseS" N
        "[BusS]" N "ServiceBinary=%12%\\bus.sys" N "[UpperS]" N "ServiceBinary=%12%\\devupper.sys" N
        "[LowerS]" N "ServiceBinary=%12%\\devicelower.sys" N "[LooseS]" N "ServiceBinary=%12%\\loose.sys" N
        "[I.NT.HW]" N "AddReg=Filters" N
        "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"upper\",\"serenum\",\"loose\"" N
        /* "lower", a NUL, "devicelower.sys", two NULs */
        "HKR,,\"LowerFilters\",0x00000001,6c,6f,77,65,72,00,64,65,76,69,63,65,6c,6f,77,65,72,2e,73,79,73,00,00" N
        "HKR,,Setting,,7" N;
    const char *const systems[] = {"w95", "w98se", "me"};
    Fs fs;
    size_t i;
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        string_file(&fs, "/in/bus.sys", "b");
        string_file(&fs, "/in/devupper.sys", "u");
        string_file(&fs, "/in/devicelower.sys", "l");
        string_file(&fs, "/in/loose.sys", "x");
        target(&fs, systems[i], "x86");
        CHECK("the .HW of a section decorated for NT is kept on 9x",
              strstr(inf(&fs), "[I.HW]" N "AddReg=Filters" N) && strstr(inf(&fs), "HKR,,Setting,,7" N));
        CHECK("a filter named by a service of the INF is named by its file",
              strstr(inf(&fs), "HKR,,UpperFilters,0x00010000,\"devupper.sys\"" N));
        CHECK("a service without a copied file stays out",
              strstr(report(&fs), "W8 filter not registered, it names a service: serenum") &&
              strstr(report(&fs), "W8 filter not registered, it names a service: loose") &&
              !strstr(report(&fs), "it names a service: upper"));
        /* DEVICELO.SYS twice, a NUL after each and one more. */
        CHECK("a list given as bytes takes the files' 8.3 names",
              find(&fs, "/out/DEVICELO.SYS") &&
              strstr(inf(&fs), "HKR,,LowerFilters,0x00000001,44,45,56,49,43,45,4c,4f,2e,53,59,53,00,"
                               "44,45,56,49,43,45,4c,4f,2e,53,59,53,00,00" N));
        clear(&fs);
    }
}

/* Rule I1: a driver is told by the name it gets, once. */
static void driver_compressed(void)
{
    size_t i;
    static const unsigned char pe[] = "MZ not compressed";
    #define TOLD "I1 compressed file, its functions are not checked; " \
        "to have them checked, expand it with EXPAND and convert again: "
    for (i = 0; i < 8; ++i) {
        static const char *const names[] = {"port.sys,port.sys", "port.sys,port.bin", "port.dll,port.bin",
            "port.sys,port.bin" N "second.sys,port.bin", "port.dat,port.bin", "port.sys", "port.sys,port.vxd", "@"};
        char text[512];
        Fs fs;
        setup(&fs);
        if (i == 7) strcpy(text, BASIC "CopyFiles=@port.sy_,@port.sys" N);    /* the second finds the first's */
        else sprintf(text, BASIC "CopyFiles=Files" N "[Files]" N "%s" N, names[i]);
        string_file(&fs, "/in/dev.inf", text);
        string_file(&fs, i == 6 ? "/in/port.vx_" : strstr(names[i], ".bin") ? "/in/port.bi_" : "/in/port.sy_", "SZDD\x88\xf0\x27\x33" "A");
        target(&fs, i == 6 ? "w95" : "w2k", "x86");
        CHECK("a compressed driver under another name is told",
              (strstr(report(&fs), i == 6 ? TOLD "port.vx_" : strstr(names[i], ".bin") ? TOLD "port.bi_" : TOLD "port.sy_") != NULL) == (i != 4));
        CHECK("once too", occurrences(report(&fs), "I1 compressed") == (i != 4));
        clear(&fs);
        /* The name alone does not make it compressed. */
        setup(&fs);
        string_file(&fs, "/in/dev.inf", text);
        item(&fs, i == 6 ? "/in/port.vx_" : strstr(names[i], ".bin") ? "/in/port.bi_" : "/in/port.sy_", pe, sizeof(pe));
        target(&fs, i == 6 ? "w95" : "w2k", "x86");
        CHECK("a file that only looks compressed is no compressed one", !strstr(report(&fs), "I1 compressed"));
        CHECK("and is read as the image it is", (strstr(report(&fs), "I1 cannot read PE image: ") != NULL) == (i != 4));
        clear(&fs);
    }
}

/* Rule I1: a compressed VxD is told as not checked on Windows 95. */
static void vxd_compressed(void)
{
    size_t i;
    #define VXD_TOLD "I1 compressed VxD, not opened; whether it runs on Windows 95 is not known: "
    for (i = 0; i < 8; ++i) {
        Fs fs;
        setup(&fs);
        string_file(&fs, "/in/dev.inf", i < 2 ? BASIC "CopyFiles=Files" N "[Files]" N "port.vxd" N : i < 4 ?
            BASIC "CopyFiles=Files" N "[Files]" N "port.vxd,port.vx_" N :
            i < 6 ? BASIC "CopyFiles=Files" N "[Files]" N "port.vxd,port.bin" N :
            BASIC "CopyFiles=Files,More" N "[Files]" N "port.vxd,port.bin" N "[More]" N "second.vxd,port.bin" N);
        string_file(&fs, i < 4 ? "/in/port.vx_" : "/in/port.bi_", "SZDD\x88\xf0\x27\x33" "A");
        target(&fs, i & 1 ? "w98" : "w95", "x86");
        CHECK("a compressed VxD is told as not checked on Windows 95",
              (strstr(report(&fs), i < 4 ? VXD_TOLD "port.vx_" : VXD_TOLD "port.bi_") != NULL) == !(i & 1));
        CHECK("and once", occurrences(report(&fs), "I1 compressed") == !(i & 1));
        clear(&fs);
    }
    /* As a driver and as a VxD, in either order: both are told. */
    for (i = 0; i < 4; ++i) {
        Fs fs;
        char text[512];
        setup(&fs);
        sprintf(text, BASIC "CopyFiles=Files" N "[Files]" N "port.%s,port.%s" N "port.%s,port.%s" N, i & 1 ? "sys" : "vxd",
                i & 2 ? "bin" : "vxd", i & 1 ? "vxd" : "sys", i & 2 ? "bin" : "vxd");
        string_file(&fs, "/in/dev.inf", text);
        string_file(&fs, i & 2 ? "/in/port.bi_" : "/in/port.vx_", "SZDD\x88\xf0\x27\x33" "A");
        target(&fs, "w95", "x86");
        CHECK("a file that is a driver and a VxD is told as both", occurrences(report(&fs), VXD_TOLD) == 1 &&
              occurrences(report(&fs), "I1 compressed file, ") == 1);
        clear(&fs);
    }
}

enum { STAYS_OUT, KEPT, KEPT_BUT_95, STAYS_OUT_ALSO };
/* A service is resolved in the sections of the device's own model: not in
 * another OS's or model's, not for a file that only another model copies or
 * that goes to no folder of drivers. */
static void nt_filters_9x_own(void)
{
    static const struct { const char *label, *services, *files, *folder; int kept; } rows[] = {
        {"the model's own service", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N "up.sys" N, "12", 1},
        {"a service another OS's section adds", "[I.NT.Services]" N "AddService=bus,2,BusS" N
         "[I.NTamd64.Services]" N "AddService=up,,UpS" N, "bus.sys" N "up.sys" N, "12", 0},
        {"a file another model copies", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N, "12", 0},
        {"a file only put over one that is there", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N,
         "bus.sys" N "up.sys,,,0x400" N, "12", 0},
        {"a file copied to no folder of drivers", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N,
         "bus.sys" N "up.sys" N, "17", 0},
        {"a service that Needs of .Services adds", "[I.NT.Services]" N "AddService=bus,2,BusS" N "Needs=Common.Services" N
         "[Common.Services]" N "Needs=More.Services" N "[More.Services]" N "AddService=up,,UpS" N, "bus.sys" N "up.sys" N, "12", KEPT},
        {"a service that the model and Needs give another file each", "[I.NT.Services]" N "AddService=up,,UpS" N
         "Needs=Common.Services" N "[Common.Services]" N "AddService=bus,2,BusS" N "AddService=up,,BusS" N,
         "bus.sys" N "up.sys" N, "12", STAYS_OUT},
        {"a service beside Needs of another INF", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N
         "Include=other.inf" N "Needs=Other.NTamd64.Services" N, "bus.sys" N "up.sys" N, "12", STAYS_OUT},
        {"a service whose file is in a folder of the maker's", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpV" N
         "[UpV]" N "ServiceBinary=%12%\\Vendor\\up.sys" N, "bus.sys" N "up.sys" N, "12", STAYS_OUT},
        {"a service whose file is in the driver store", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpD" N
         "[UpD]" N "ServiceBinary=%13%\\up.sys" N, "bus.sys" N "up.sys" N, "13", KEPT},
        {"two files under one name", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N,
         "bus.sys" N "up.sys" N "up.sys,bus.sys" N, "12", STAYS_OUT},
        {"a second file put over the first", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N,
         "bus.sys" N "up.sys,bus.sys,,09216" N "up.sys" N, "12", STAYS_OUT},
        {"the same file put over itself", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N,
         "bus.sys" N "up.sys,,,0x400" N "up.sys" N, "12", KEPT},
        {"a service named by System32", "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpW" N
         "[UpW]" N "ServiceBinary=%10%\\System32\\Drivers\\up.sys" N, "bus.sys" N "up.sys" N, "12", KEPT},
        {"a service beside Needs that an Include can answer", "[I.NT.Services]" N "Include=other.inf" N "Needs=Common.Services" N
         "[Common.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N "up.sys" N, "12", STAYS_OUT},
        {"a service whose Needs go round", "[I.NT.Services]" N "AddService=up,,UpS" N
         "Needs=Common.Services" N "[Common.Services]" N "Needs=Common.Services" N "AddService=bus,2,BusS" N,
         "bus.sys" N "up.sys" N, "12", KEPT},
        {"a service beside Needs that no section has", "[I.NT.Services]" N "Needs=Gone.Services" N
         "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N "up.sys" N, "12", KEPT},
        {"a service with one file name in two folders", "[I.NT.Services]" N "AddService=up,,UpS" N
         "Needs=Common.Services" N "[Common.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpT" N
         "[UpT]" N "ServiceBinary=%11%\\up.sys" N, "bus.sys" N "up.sys" N, "12", STAYS_OUT},
        {"a file that only a section for another system copies", "[Extra]" N "AlsoInstall=Extra.NTamd64" N
         "[Extra.NTamd64]" N "CopyFiles=More" N "[More]" N "up.sys" N
         "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N, "12", STAYS_OUT_ALSO},
        {"a file that another model's own section copies", "[Extra]" N "AlsoInstall=J.NT" N
         "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N, "12", STAYS_OUT_ALSO},
        {"a file that a section of Needs copies, but on Windows 95", "[Extra]" N "Needs=Extra,Common" N
         "[Common]" N "CopyFiles=More" N "[More]" N "up.sys" N
         "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N, "12", KEPT_BUT_95},
        {"a file that a section copies whose Needs can be a system INF's", "[Extra]" N "Include=other.inf" N "Needs=Common" N
         "[Common]" N "CopyFiles=More" N "[More]" N "up.sys" N
         "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N, "12", STAYS_OUT_ALSO},
        {"a file that a section of AlsoInstall copies, but on Windows 95", "[Extra]" N "CopyFiles=More" N "[More]" N "up.sys" N
         "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N, "bus.sys" N, "12", KEPT_BUT_95},
    };
    const char *const systems[] = {"w95", "w98se", "me"};
    char text[2048];
    size_t i, k;
    int kept;
    Fs fs;
    for (i = 0; i < COUNT(rows); ++i)
        for (k = 0; k < COUNT(systems); ++k) {
            setup(&fs);
            sprintf(text, "[Version]" N "Signature=\"$WINDOWS NT$\"" N "Class=USB" N "[Manufacturer]" N
                "Vendor=Models" N "[Models]" N "Bus = I,USB\\OK" N "Other = J,USB\\TWO" N
                "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "bus.sys=1" N "up.sys=1" N
                "[DestinationDirs]" N "DefaultDestDir=12" N "Files=%s" N
                "[I.NT]" N "CopyFiles=Files" N "%s[Files]" N "%s"
                "[J.NT]" N "CopyFiles=JFiles" N "[JFiles]" N "bus.sys" N "up.sys" N
                "%s[J.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpS" N
                "[BusS]" N "ServiceBinary=%%12%%\\bus.sys" N "[UpS]" N "ServiceBinary=%%12%%\\up.sys" N
                "[I.NT.HW]" N "%s" N "[Common.HW]" N "AddReg=Filters" N
                "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"up\"" N,
                rows[i].folder, rows[i].kept >= KEPT_BUT_95 ? "AlsoInstall=Extra" N : "", rows[i].files, rows[i].services,
                i & 1 ? "Needs=Common.HW" : "AddReg=Filters");      /* by itself, or by Needs */
            string_file(&fs, "/in/dev.inf", text);
            string_file(&fs, "/in/bus.sys", "b");
            string_file(&fs, "/in/up.sys", "u");
            target(&fs, systems[k], "x86");
            kept = rows[i].kept == KEPT || (rows[i].kept == KEPT_BUT_95 && k);
            CHECK(rows[i].label, !!strstr(inf(&fs), "HKR,,UpperFilters,0x00010000,\"up.sys\"" N) == kept &&
                  !!strstr(report(&fs), "it names a service: up") == !kept);
            clear(&fs);
        }
}

/* LAYERS of 16 sections that each need all of the next: read once per path
 * they would never end. Read once each they are followed to the end, and the
 * filter stays out only where they are more than are read for one device. */
static void nt_filters_9x_wide(int layers)
{
    static char text[240 * 1024];
    Fs fs;
    int layer, i, k, n;
    clock_t start;
    n = sprintf(text, "[Version]" N "Signature=\"$WINDOWS NT$\"" N "Class=USB" N "[Manufacturer]" N
        "Vendor=Models" N "[Models]" N "One = I,USB\\ONE" N
        "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "up.sys=1" N
        "[DestinationDirs]" N "DefaultDestDir=12" N "[I.NT]" N "CopyFiles=A" N "[A]" N "up.sys" N
        "[UpS]" N "ServiceBinary=%%12%%\\up.sys" N "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"up\"" N
        "[I.NT.Services]" N "Needs=Sx0" N "[I.NT.HW]" N "Needs=Hx0" N "AddReg=Filters" N);
    for (layer = 0; layer < layers; ++layer)
        for (i = 0; i < 16; ++i)
            for (k = 0; k < 2; ++k) {
                int j;
                n += sprintf(text + n, "[%cx%x]" N "%s" N "Needs=", k ? 'H' : 'S', layer * 16 + i, k ? "Text=1" : "AddService=up,,UpS");
                for (j = 0; j < 16; ++j)
                    n += sprintf(text + n, "%s%cx%x", j ? "," : "", k ? 'H' : 'S', (layer + 1) * 16 + j);
                n += sprintf(text + n, N);
            }
    setup(&fs);
    string_file(&fs, "/in/dev.inf", text);
    string_file(&fs, "/in/up.sys", "u");
    start = clock();
    target(&fs, "w98se", "x86");
    CHECK("a wide net of Needs is passed over quickly", clock() - start < 2 * CLOCKS_PER_SEC);
    if (layers * 16 > 255)
        CHECK("a wide net of Needs is not read without end", !strstr(inf(&fs), "UpperFilters") &&
              strstr(report(&fs), "W8 filter not registered, it names a service: up"));
    else
        CHECK("a deep net of Needs is followed to its end", strstr(inf(&fs), "UpperFilters") != NULL);
    clear(&fs);
}

/* A section that is named directly and at the end of a long chain counts
 * either way round. */
static void nt_filters_9x_order(void)
{
    static const char *const needs[2] = { "Shared,L1", "L1,Shared" };
    char text[4096];
    Fs fs;
    int order, hw, i, n;
    for (order = 0; order < 4; ++order) {
        hw = order >> 1;
        n = sprintf(text, "[Version]" N "Signature=\"$WINDOWS NT$\"" N "Class=USB" N "[Manufacturer]" N
            "Vendor=Models" N "[Models]" N "One = I,USB\\ONE" N "Two = J,USB\\TWO" N
            "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "up.sys=1" N "down.sys=1" N
            "[DestinationDirs]" N "DefaultDestDir=12" N "[I.NT]" N "CopyFiles=A" N "[A]" N "up.sys" N
            "[J.NT]" N "CopyFiles=B" N "[B]" N "down.sys" N "[J.NT.Services]" N "AddService=up,,DownS" N
            "[UpS]" N "ServiceBinary=%%12%%\\up.sys" N "[DownS]" N "ServiceBinary=%%12%%\\down.sys" N
            "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"up\"" N "[J.NT.HW]" N "AddReg=Rest" N "[Rest]" N "HKR,,Rest,,1" N
            "[I.NT.HW]" N "%s%s" N "[I.NT.Services]" N "%s%s" N, hw ? "Needs=" : "AddReg=Filters",
            hw ? needs[order & 1] : "", hw ? "AddService=up,,UpS" : "Needs=", hw ? "" : needs[order & 1]);
        n += sprintf(text + n, "[Shared]" N "%s" N, hw ? "AddReg=Filters" : "AddService=up,,UpS");
        for (i = 1; i <= 9; ++i)
            n += sprintf(text + n, i < 9 ? "[L%d]" N "Needs=L%d" N : "[L%d]" N "Needs=Shared" N, i, i + 1);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", text);
        string_file(&fs, "/in/up.sys", "u");
        string_file(&fs, "/in/down.sys", "d");
        target(&fs, "w98se", "x86");
        CHECK("the order of Needs decides nothing", strstr(inf(&fs), "UpperFilters") != NULL);
        clear(&fs);
    }
}

/* A .HW section that needs itself, or one that is not there, still names just
 * what it names: another device's filter list stays that device's. */
static void nt_filters_9x_round(void)
{
    static const char *const needs[] = {"J.NT.HW", "Loop", "Gone.HW"};
    const char *const systems[] = {"w95", "w98se", "me"};
    char text[2048];
    size_t i, k;
    Fs fs;
    for (i = 0; i < COUNT(needs); ++i)
        for (k = 0; k < COUNT(systems); ++k) {
            setup(&fs);
            sprintf(text, "[Version]" N "Signature=\"$WINDOWS NT$\"" N "Class=USB" N "[Manufacturer]" N
                "Vendor=Models" N "[Models]" N "One = I,USB\\ONE" N "Two = J,USB\\TWO" N
                "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "up.sys=1" N "own.sys=1" N
                "[DestinationDirs]" N "DefaultDestDir=12" N
                "[I.NT]" N "CopyFiles=A" N "[A]" N "up.sys" N "own.sys" N "[J.NT]" N "CopyFiles=B" N "[B]" N "own.sys" N
                "[I.NT.Services]" N "AddService=up,,UpS" N "[UpS]" N "ServiceBinary=%%12%%\\up.sys" N
                "[I.NT.HW]" N "AddReg=Filters" N "[J.NT.HW]" N "Needs=%s" N "AddReg=Rest" N
                "[Loop]" N "Needs=Loop,J.NT.HW" N "[Rest]" N "HKR,,Rest,,1" N
                "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"up\"" N, needs[i]);
            string_file(&fs, "/in/dev.inf", text);
            string_file(&fs, "/in/up.sys", "u");
            string_file(&fs, "/in/own.sys", "o");
            target(&fs, systems[k], "x86");
            CHECK("a .HW section that needs itself or none names its own lists only",
                  strstr(inf(&fs), "HKR,,UpperFilters,0x00010000,\"up.sys\"" N) && !strstr(report(&fs), "W8 filter not"));
            clear(&fs);
        }
}

/* Many devices, each with its own .HW sibling and filter list. */
static void nt_filters_9x_many(void)
{
    enum { DEVICES = 4000 };
    char *text = malloc(DEVICES * 300 + 1000);
    Fs fs;
    int i, n;
    clock_t start;
    CHECK("memory", text != NULL);
    if (!text)
        return;
    n = sprintf(text, "[Version]" N "Signature=\"$WINDOWS NT$\"" N "Class=USB" N "[Manufacturer]" N "Vendor=Models" N
        "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "up.sys=1" N "[DestinationDirs]" N
        "DefaultDestDir=12" N "[UpS]" N "ServiceBinary=%%12%%\\up.sys" N "[F]" N "up.sys" N "[Models]" N);
    for (i = 0; i < DEVICES; ++i)
        n += sprintf(text + n, "D%d = I%d,USB\\VID_1&PID_%04X" N, i, i, i);
    for (i = 0; i < DEVICES; ++i)
        n += sprintf(text + n, "[I%d.NT]" N "CopyFiles=F" N "[I%d.NT.Services]" N "AddService=up,,UpS" N "[I%d.NT.HW]" N
            "AddReg=R%d" N "[R%d]" N "HKR,,UpperFilters,0x00010000,\"up\"" N, i, i, i, i, i);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", text);
    string_file(&fs, "/in/up.sys", "u");
    start = clock();
    target(&fs, "w95", "x86");
    /* 1.9 takes 25 times as long as this converter: the limit is far from both. */
    CHECK("an INF of thousands of devices is converted in seconds", clock() - start < 5 * CLOCKS_PER_SEC);
    CHECK("each with its filter", occurrences(inf(&fs), "HKR,,UpperFilters,0x00010000,\"up.sys\"") == DEVICES);
    clear(&fs);
    free(text);
}

/* Two models share one filter list and give the service it names a file each,
 * or only one of them has it:
 * no one list serves both, and the report says why it is left out. */
static void nt_filters_9x_two(void)
{
    const char *const systems[] = {"w95", "w98se", "me", "w95", "w98se", "me", "w95", "w98se", "me"};
    size_t k;
    char text[2048];
    Fs fs;
    for (k = 0; k < COUNT(systems); ++k) {
        setup(&fs);
        sprintf(text,
            "[Version]" N "Signature=\"$WINDOWS NT$\"" N "Class=USB" N "[Manufacturer]" N
            "Vendor=Models" N "[Models]" N "One = I,USB\\ONE" N "Two = J,USB\\TWO" N
            "[SourceDisksNames]" N "1=\"Disk\"" N "[SourceDisksFiles]" N "bus.sys=1" N "upa.sys=1" N "upb.sys=1" N
            "[DestinationDirs]" N "DefaultDestDir=12" N
            "[I.NT]" N "CopyFiles=A" N "[A]" N "bus.sys" N "upa.sys" N
            "[J.NT]" N "CopyFiles=B" N "[B]" N "bus.sys" N "upb.sys" N "%s" N
            "[I.NT.Services]" N "AddService=bus,2,BusS" N "AddService=up,,UpA" N
            "[J.NT.Services]" N "AddService=bus,2,BusS" N "%s"
            "[BusS]" N "ServiceBinary=%%12%%\\bus.sys" N "[UpA]" N "ServiceBinary=%%12%%\\upa.sys" N
            "[UpB]" N "ServiceBinary=%%12%%\\%s" N
            "[I.NT.HW]" N "AddReg=Filters" N "[J.NT.HW]" N "AddReg=Filters" N
            "[Filters]" N "HKR,,\"UpperFilters\",0x00010000,\"up\"" N,
            /* the third brings its own file under the first one's name */
            k < 6 ? "" : "upa.sys,upb.sys",
            k / 3 == 1 ? "" : "AddService=up,,UpB" N,       /* the second has no such service */
            k < 6 ? "upb.sys" : "upa.sys");
        string_file(&fs, "/in/dev.inf", text);
        string_file(&fs, "/in/bus.sys", "b");
        string_file(&fs, "/in/upa.sys", "u");
        string_file(&fs, "/in/upb.sys", "v");
        target(&fs, systems[k], "x86");
        CHECK("two devices with a file each for one filter service",
              !strstr(inf(&fs), "UpperFilters") &&
              strstr(report(&fs), "W8 filter not registered, devices of the INF that share the list differ in this "
                     "service (convert one device at a time): up"));
        clear(&fs);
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
        "W11 [Install] *IfType=6 -> dropped | keyword unknown to Windows before Vista" N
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


/* W30: what the driver host needs of a serial package on NT 3.1 to 4.0. */
#define SERIAL_INF(class, file, hardware) \
    "[Version]" N "Signature=\"$Windows NT$\"" N class N "[Manufacturer]" N "V=Models" N "[Models]" N \
    "A=One,X\\VID_0001" N "B=Two,X\\VID_0002" N "[DestinationDirs]" N "Files=12" N "[Files]" N file N \
    "[One.NT]" N "CopyFiles=Files" N "[One.NT.Services]" N "AddService=Svc,2,SvcInst" N \
    "[Two.NT]" N "CopyFiles=Files" N "[Two.NT.Services]" N "AddService=Svc,2,SvcInst" N hardware \
    "[SvcInst]" N "ServiceType=1" N "StartType=3" N "ErrorControl=1" N "ServiceBinary=%12%\\" file N
#define WIDE_PORTNAME "MZ..P\0o\0r\0t\0N\0a\0m\0e\0\0\0"
#define WIDE_PRINTER "MZ..P\0o\0r\0t\0N\0a\0m\0e\0\0\0L\0P\0T\0\0\0"
#define WIDE_COMPORT "MZ.F\0T\0D\0I\0B\0U\0S\0\\\0C\0O\0M\0P\0O\0R\0T\0&\0V\0I\0D\0_\0\0\0"
#define ANY_PORT "HKR,,PortName,0x00000002,\"COM*\"" N
#define BUS_DATA "HKR,,ConfigData,0x00010001,0x14" N

/* HOSTCTL's import of an INF text for the service NAME, as its /parse shows
 * it; the caller frees it. */
static char *imported(const char *text, const char *name)
{
    static char path[1024];
    INFPRINT print = {tmpfile(), 0};
    INFOPS ops = {NULL, infPrintCreate, infPrintSet, infPrintRemove, infPrintClose, infPrintSection,
                  NULL, infPrintNote, NULL};
    INFHELDFILE file;
    INFHELD held;
    char *out;
    long n;
    if (!print.out)
        abort();
    memset(&file, 0, sizeof(file));
    memset(&held, 0, sizeof(held));
    file.doc.text = dupstr(text);
    if (infSplit(&file.doc) != INF_OK)
        abort();
    held.inf = &file;
    held.count = 1;
    held.name = name;
    held.idPath = path;
    strcpy(path, "AddReg\\");
    ops.context = &print;
    infImportHeld(&held, &ops, NULL);
    infFree(&file.doc);
    n = ftell(print.out);
    rewind(print.out);
    out = malloc((size_t)n + 1);
    if (!out || fread(out, 1, (size_t)n, print.out) != (size_t)n)
        abort();
    out[n] = 0;
    fclose(print.out);
    return out;
}

/* How often HOSTCTL writes LINE, a value of the hardware part, for the
 * two devices of a serial case. */
static unsigned reaches(Fs *fs, const char *line)
{
    char *out = imported(inf(fs), "Svc"), text[256];
    unsigned n;
    sprintf(text, "\\Hardware | %s\n", line);
    n = (unsigned)occurrences(out, text);
    free(out);
    return n;
}
#define PORT_HERE "\"PortName\" | REG_SZ | \"COM*\""
#define BUS_HERE "\"ConfigData\" | REG_DWORD | 20"

static void serial_case(Fs *fs, const char *text, const char *file, const void *image, size_t size, const char *os)
{
    setup(fs);
    string_file(fs, "/in/dev.inf", text);
    item(fs, file, image, size);
    target(fs, os, "x86");
}

static void serial_settings(void)
{
    static const char ports[] = SERIAL_INF("Class=Ports", "ser.sys", "");
    static const char guid[] = SERIAL_INF("ClassGUID={4d36e978-e325-11ce-bfc1-08002be10318}", "ser.sys", "");
    static const char named[] = SERIAL_INF("Class=Ports", "ser.sys",
        "[Two.NT.HW]" N "AddReg=Hard" N "[Hard]" N "HKR,,PortName,,\"COM9\"" N);
    static const char listed[] = SERIAL_INF("Class=Ports", "ser.sys",
        "[Two.NT.HW]" N "AddReg=Hard" N "[Hard]" N "HKR,,LatencyTimer,0x00010001,16" N
        "HKR,,Table,1,11,00,3F,3F,10,27,\\" N "  00,00,88,13" N);
    static const char foreign[] = SERIAL_INF("Class=Ports", "ser.sys",
        "[Two.NT.HW]" N "AddReg=Name.NTamd64" N "[Name.NTamd64]" N "HKR,,PortName,,\"COM9\"" N);
    static const char printer[] = SERIAL_INF("Class=Ports", "ser.sys",
        "[One.NT]" N "AddReg=Serial" N "[Serial]" N "HKR,,PortSubClass,1,01" N
        "[Two.NT]" N "AddReg=Printer" N "[Printer]" N "HKR,,PortSubClass,1,00" N);
#define GIVES_NONE(flags) SERIAL_INF("Class=Ports", "ser.sys", "[Two.NT.HW]" N "AddReg=Hard" N "[Hard]" N "HKR,,PortName," flags N)
    static const char *const nothing[] = {GIVES_NONE("0x20,\"COM9\""), GIVES_NONE("0x00000010"), GIVES_NONE("0x4")};
    static const char yields[] = SERIAL_INF("Class=Ports", "ser.sys",
        "[Two.NT]" N "AddReg=Serial" N "[Serial]" N "HKR,,PortSubClass,1,01" N "HKR,,PortSubClass,3,00" N);
    static const char replaced[] = SERIAL_INF("Class=Ports", "ser.sys",
        "[Two.NT]" N "AddReg=Serial" N "[Serial]" N "HKR,,PortSubClass,1,01" N "HKR,,PortSubClass,0x21,00" N);
    static const char *const taken[] = {
        SERIAL_INF("Class=Ports", "ser.sys", "[Two.NT.HW]" N "AddReg=Hard" N "AddReg=Back" N "[Hard]" N "HKR,,PortName,,\"COM9\"" N
            "[Back]" N "HKR,,PortName,4" N),
        SERIAL_INF("Class=Ports", "ser.sys", "[Two.NT.HW]" N "AddReg=Hard" N "AddReg=Back" N "[Hard]" N "HKR,,LatencyTimer,0x00010001,16" N
            "[Back]" N "HKR,,PortName,4" N)};
    static const char bus[] = SERIAL_INF("Class=USB", "ftdibus.sys", "");
    static const char other[] = SERIAL_INF("Class=USB", "ser.sys", "");
    static const char *const systems[] = {"nt31", "nt35", "nt351", "nt4"}, *const without[] = {"w95", "w98se", "me", "w2k", "xp"};
    Fs fs;
    size_t i;
    for (i = 0; i < COUNT(systems); ++i) {
        serial_case(&fs, ports, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), systems[i]);
        CHECK("W30 each install section of a port asks the host for a name", occurrences(inf(&fs), ANY_PORT) == 2 &&
              occurrences(inf(&fs), "[One.NT.HW]" N "AddReg=DP") == 1 && occurrences(inf(&fs), "[Two.NT.HW]" N "AddReg=DP") == 1 &&
              occurrences(report(&fs), "W30 ") == 2);
        CHECK("W30 HOSTCTL reads the port's name", reaches(&fs, PORT_HERE) == 2);
        clear(&fs);
        serial_case(&fs, bus, "/in/ftdibus.sys", WIDE_COMPORT, sizeof(WIDE_COMPORT), systems[i]);
        CHECK("W30 FTDI's bus driver is told to make its port", occurrences(inf(&fs), BUS_DATA) == 2 && !strstr(inf(&fs), "PortName"));
        CHECK("W30 HOSTCTL reads the bus driver's setting", reaches(&fs, BUS_HERE) == 2);
        clear(&fs);
    }
    for (i = 0; i < COUNT(without); ++i) {
        serial_case(&fs, ports, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), without[i]);
        CHECK("W30 for the driver host alone", !strstr(inf(&fs), "COM*") && !strstr(report(&fs), "W30 "));
        clear(&fs);
    }
    serial_case(&fs, guid, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 the class by its GUID", occurrences(inf(&fs), ANY_PORT) == 2);
    clear(&fs);
    serial_case(&fs, named, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 a name the INF gives stays", occurrences(inf(&fs), ANY_PORT) == 1 && strstr(inf(&fs), "HKR,,PortName,,\"COM9\"" N));
    CHECK("W30 HOSTCTL reads both names", reaches(&fs, PORT_HERE) == 1 && reaches(&fs, "\"PortName\" | REG_SZ | \"COM9\"") == 1);
    clear(&fs);
    serial_case(&fs, listed, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 beside the INF's own hardware settings", occurrences(inf(&fs), ANY_PORT) == 2 &&
          strstr(inf(&fs), "[Two.NT.HW]" N "AddReg = Hard,DP") && strstr(inf(&fs), "LatencyTimer"));
    CHECK("W30 HOSTCTL reads the name beside the INF's own hardware settings", reaches(&fs, PORT_HERE) == 2 &&
          reaches(&fs, "\"LatencyTimer\" | REG_DWORD | 16") == 1 &&
          reaches(&fs, "\"Table\" | REG_BINARY | 11 00 3F 3F 10 27 00 00 88 13") == 1);
    clear(&fs);
    for (i = 0; i < COUNT(nothing); ++i) {
        serial_case(&fs, nothing[i], "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
        CHECK("W30 beside a line that gives no value", reaches(&fs, PORT_HERE) == 2);
        clear(&fs);
    }
    serial_case(&fs, yields, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 beside a value that a later line yields to", reaches(&fs, PORT_HERE) == 2);
    clear(&fs);
    serial_case(&fs, replaced, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 not for a printer port of a replaced value", reaches(&fs, PORT_HERE) == 1);
    clear(&fs);
    {
        static char text[4096];
        int k;
        strcpy(text, SERIAL_INF("Class=Ports", "ser.sys", "[N]" N "[Two.NT.HW]" N "AddReg=%Lists%" N "[Strings]" N "Lists=\"N"));
        text[strstr(text, "[SvcInst]") - text] = 0;
        for (k = 1; k < 64; ++k) strcat(text, ",N");
        strcat(text, "\"" N "[SvcInst]" N "ServiceType=1" N "StartType=3" N "ErrorControl=1" N "ServiceBinary=%12%\\ser.sys" N);
        serial_case(&fs, text, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
        CHECK("W30 beside a string that names 64 lists", reaches(&fs, PORT_HERE) == 2);
        clear(&fs);
        strcpy(text, SERIAL_INF("Class=Ports", "ser.sys", "[Hard]" N "HKR,,LatencyTimer,0x00010001,16" N
            "[Name]" N "HKR,,PortName,,\"COM9\"" N "[Two.NT.HW]" N "AddReg=%Lists%" N "[Strings]" N "Lists=\"Hard , Name\""));
        text[strstr(text, "[SvcInst]") - text] = 0;
        strcat(text, N "[SvcInst]" N "ServiceType=1" N "StartType=3" N "ErrorControl=1" N "ServiceBinary=%12%\\ser.sys" N);
        serial_case(&fs, text, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
        CHECK("the lists that a string names are kept", strstr(inf(&fs), "[Hard]") && strstr(inf(&fs), "[Name]"));
        CHECK("W30 beside a string that names lists with a value", occurrences(inf(&fs), ANY_PORT) == 1);
        CHECK("HOSTCTL reads the lists that a string names", reaches(&fs, "\"PortName\" | REG_SZ | \"COM9\"") == 1 &&
              reaches(&fs, "\"LatencyTimer\" | REG_DWORD | 16") == 1);
        clear(&fs);
        {
            char *at = strstr(text, "Lists=\"Hard , Name\""), *end = at + 19;
            memmove(at + 15, end, strlen(end) + 1);
            memcpy(at, "Lists=Hard,Name", 15);
        }
        serial_case(&fs, text, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
        {
            Fs other;
            char local[4096], *at;
            /* the same with the strings of a language alone, and with a string inside a name */
            strcpy(local, text);
            at = strstr(local, "[Strings]");
            memmove(at + 14, at + 9, strlen(at + 9) + 1);
            memcpy(at, "[Strings.0409]", 14);
            serial_case(&other, local, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
            CHECK("the lists of a language's string are kept", strstr(inf(&other), "[Hard]") && strstr(inf(&other), "[Name]"));
            clear(&other);
            strcpy(local, text);
            at = strstr(local, "Lists=Hard,Name");
            memcpy(at, "Lists=Hard,Na  ", 15);
            at = strstr(local, "AddReg=%Lists%");
            memmove(at + 16, at + 14, strlen(at + 14) + 1);
            memcpy(at + 14, "me", 2);
            serial_case(&other, local, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
            CHECK("a string inside a list's name", strstr(inf(&other), "[Hard]") && strstr(inf(&other), "[Name]"));
            clear(&other);
        }
        CHECK("the lists that an unquoted string names are kept", strstr(inf(&fs), "[Hard]") && strstr(inf(&fs), "[Name]") &&
              occurrences(inf(&fs), ANY_PORT) == 1 && reaches(&fs, "\"PortName\" | REG_SZ | \"COM9\"") == 1);
        clear(&fs);
    }
    serial_case(&fs, foreign, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 beside a value in a list for another processor", reaches(&fs, PORT_HERE) == 2);
    clear(&fs);
    for (i = 0; i < COUNT(taken); ++i) {
        serial_case(&fs, taken[i], "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
        CHECK("W30 beside a value that is taken back", reaches(&fs, PORT_HERE) == 2);
        clear(&fs);
    }
    for (i = 63; i < 67; ++i) {     /* HOSTCTL reads 64 lists of a line */
        static char text[4096];
        size_t k;
        strcpy(text, SERIAL_INF("Class=Ports", "ser.sys", "[None]" N "[Two.NT.HW]" N "AddReg=None"));
        text[strstr(text, "[SvcInst]") - text] = 0;
        for (k = 1; k < (i < 66 ? i : 64); ++k) strcat(text, ",None");
        if (i == 66) strcat(text, ",Late" N "[Late]" N "HKR,,PortName,,\"COM9\"");
        strcat(text, N "[SvcInst]" N "ServiceType=1" N "StartType=3" N "ErrorControl=1" N "ServiceBinary=%12%\\ser.sys" N);
        serial_case(&fs, text, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
        CHECK(i < 66 ? "W30 beside a line with as many lists as HOSTCTL reads" : "W30 beside a value that HOSTCTL does not read",
              reaches(&fs, PORT_HERE) == 2);
        clear(&fs);
    }
    serial_case(&fs, ports, "/in/ser.sys", WIDE_PRINTER, sizeof(WIDE_PRINTER), "nt4");
    CHECK("W30 not for a driver of printer ports", !strstr(inf(&fs), "COM*") && !strstr(report(&fs), "W30 "));
    clear(&fs);
    serial_case(&fs, printer, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 not for a printer port of the INF", occurrences(inf(&fs), ANY_PORT) == 1 &&
          strstr(inf(&fs), "[One.NT.HW]") && !strstr(inf(&fs), "[Two.NT.HW]"));
    clear(&fs);
    serial_case(&fs, ports, "/in/ser.sys", "MZ no such name", 16, "nt4");
    CHECK("W30 not for a driver that reads no PortName", !strstr(inf(&fs), "COM*"));
    clear(&fs);
    serial_case(&fs, other, "/in/ser.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 not for a device of another class", !strstr(inf(&fs), "COM*"));
    clear(&fs);
    serial_case(&fs, bus, "/in/ftdibus.sys", WIDE_PORTNAME, sizeof(WIDE_PORTNAME), "nt4");
    CHECK("W30 not for another driver of the file's name", !strstr(inf(&fs), "ConfigData"));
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
        CHECK("Unrecognized registry values retained", strstr(inf(&fs), "*SpeedDuplex") &&
              strstr(inf(&fs), "Ndi\\params\\JumboPacket"));
        if (i == 1 || i == 2) {
            CHECK("W18 catalogs dropped and reported on 9x", !strstr(inf(&fs), "CatalogFile") &&
                  !find(&fs, "/out/good.cat") && !find(&fs, "/out/wrong.cat") &&
                  occurrences(report(&fs), "W18 catalog dropped: the 9x setup engine asks for it and checks no signature" N) == 2);
        } else {
            CHECK("W18 applicable catalog kept and reported on NT", strstr(inf(&fs), "CatalogFile=good.cat" N) &&
                  find(&fs, "/out/good.cat") && !strstr(inf(&fs), "CatalogFile.NTamd64") &&
                  !find(&fs, "/out/wrong.cat") && strstr(report(&fs), "catalog no longer matches"));
        }
        CHECK("W13 recent directives dropped", !strstr(inf(&fs), "FeatureScore=") &&
              !strstr(inf(&fs), "[I.NT.Components]") && !strstr(inf(&fs), "[I.NT.Software]") &&
              !strstr(inf(&fs), "AddEventProvider=") && !strstr(inf(&fs), "[I.NT.Filters]"));
        if (i < 6) {
            CHECK("W3 lockdown and W11 pre-Vista keywords dropped",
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
                  !strstr(inf(&fs), "[I.Services]") && strstr(inf(&fs), "[I.HW]") &&
                  !strstr(inf(&fs), "[I.Interfaces]") && !strstr(inf(&fs), "[I.CoInstallers]"));
            CHECK("W6 legacy destination", strstr(inf(&fs), "DefaultDestDir = 10,system32\\drivers" N));
            CHECK("W10 DWORD, expandable and multi-string",
                  strstr(inf(&fs), "HKR,,Dword,0x00000003,78,56,34,12" N) &&
                  strstr(inf(&fs), "HKR,,Expand,0x00000000,\"%12%\\file\"") &&
                  strstr(inf(&fs), "HKR,,Multi,0x00010000,a,b") && strstr(report(&fs), "multi-string retained"));
            CHECK("W9 the 9x WDM loader preserves the INF's class",
                  strstr(inf(&fs), "Class=Net" N) && strstr(inf(&fs), "ClassGuid={4D36E972-") &&
                  strstr(inf(&fs), i == 1 ? "DevLoader,,*WDMKIT" : "DevLoader,,*ntkern") &&
                  strstr(inf(&fs), "NTMPDriver,,driver.sys") && !strstr(inf(&fs), "DeviceVxDs"));
            CHECK("W9 leaves the vendor's registry values",
                  strstr(inf(&fs), "HKR,Ndi,Service,0,DeviceSvc") &&
                  strstr(inf(&fs), "HKLM,Ndi,Service,0,Absolute") &&
                  strstr(inf(&fs), "HKR,Ndi,DeviceID,0,Vendor") &&
                  strstr(inf(&fs), "HKR,Ndi\\Interfaces,LowerRange,0,ethernet"));
            if (i == 2)
                CHECK("W7 the 98 SE audio Needs spelling", strstr(inf(&fs), "WDMAUDIO.Registration" N));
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
    CHECK("W16 steps once per INF", occurrences(report(&fs), "W16 HOSTCTL install Svc svc.sys /inf dev.inf") == 1);
    clear(&fs);
    serial_settings();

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

static void network_imports(void)
{
    static const char input[] =
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N
        "ClassGuid={4D36E972-E325-11CE-BFC1-08002BE10318}" N
        "[Manufacturer]" N "Vendor=Models" N "[Models]" N "Device=Install,PCI\\VEN_0001" N
        "[Install.NT]" N "CopyFiles=@net.sys" N
        "[Install.NT.Services]" N "AddService=NetDevice,2,Service" N
        "[Service]" N "ServiceBinary=%12%\\net.sys" N
        "[DestinationDirs]" N "DefaultDestDir=12" N;
    static const char *const names[] = {"NdisMRegisterMiniportDriver", "NdisMSetMiniportAttributes"};
    static const char *const native[] = {"NdisMRegisterMiniport"};
    static const char *const targets[] = {"w98se", "nt4"};
    static const char network_note[] =
        "Network drivers: rdc-winwdm has no NDIS layer; this conversion covers the WDM parts only "
        "and the adapter is not expected to work." N;
    unsigned char binary[1536];
    size_t i;
    Fs fs;

    image(binary, 0, "ndis.sys", names, COUNT(names), 0);
    for (i = 0; i < COUNT(targets); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        item(&fs, "/in/net.sys", binary, sizeof(binary));
        CHECK(targets[i], target(&fs, targets[i], "x86") == 1 &&
              strstr(inf(&fs), "Class=Net" N) && strstr(inf(&fs), "ClassGuid={4D36E972-") &&
              find(&fs, "/out/net.sys"));
        CHECK("Network conversion adds no NetDi registration",
              !strstr(inf(&fs), "HKR,Ndi") && !strstr(inf(&fs), "DeviceVxDs"));
        if (i == 0)
            CHECK("98 SE uses the WDM loader and destination",
                  strstr(inf(&fs), "HKR,,DevLoader,,*ntkern" N) &&
                  strstr(inf(&fs), "HKR,,NTMPDriver,,net.sys" N) &&
                  strstr(inf(&fs), "DefaultDestDir = 10,system32\\drivers" N));
        else
            CHECK("NT 4.0 retains the service and reports the generic host step",
                  strstr(inf(&fs), "AddService=NetDevice,2,Service" N) &&
                  strstr(inf(&fs), "ServiceBinary=%12%\\net.sys" N) &&
                  strstr(report(&fs), "W16 HOSTCTL install NetDevice net.sys /inf dev.inf" N));
        CHECK("Network imports missing on the target appear in the summary",
              strstr(report(&fs), "I8 missing: ndis.sys!NdisMRegisterMiniportDriver" N) &&
              strstr(report(&fs), "I8 missing: ndis.sys!NdisMSetMiniportAttributes" N) &&
              strstr(report(&fs), "Missing functions:" N
                     "ndis.sys!NdisMRegisterMiniportDriver" N "ndis.sys!NdisMSetMiniportAttributes" N));
        CHECK("Network compatibility note occurs once", occurrences(report(&fs), network_note) == 1);
        clear(&fs);
    }

    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    image(binary, 0, "ndis.sys", native, COUNT(native), 0);
    item(&fs, "/in/net.sys", binary, sizeof(binary));
    CHECK("98 SE native NDIS export is available and the network note is informational",
          target(&fs, "w98se", "x86") == 0 &&
          strstr(report(&fs), "I2 native: ndis.sys!NdisMRegisterMiniport" N) &&
          occurrences(report(&fs), network_note) == 1);
    clear(&fs);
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
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@page.dll" N);
    image(b, 0, "kernel32.dll", uses, COUNT(uses), 0);
    i = b[60] + 256U * b[61] + 24 + 68;
    b[i] = 2;                          /* IMAGE_SUBSYSTEM_WINDOWS_GUI */
    item(&fs, "/in/page.dll", b, sizeof(b));
    CHECK("a user-mode DLL's unchecked imports are not missing functions",
          run(&fs, NULL, &missing, COUNT(args), args) != 1 && (!missing || !*missing) && !fs.console[0] &&
          strstr(report(&fs), "I8 not checked: kernel32.dll!Native"));
    InfConvFree(missing);
    clear(&fs);

    /* A kernel driver whose header names a user-mode subsystem: told by its
     * extension, or by a kernel module anywhere among its imports. What is
     * missing is in a module that no table holds. */
    for (i = 0; i < 6; ++i) {
        static const char *const beside[] = {"other.dll", "ntoskrnl.exe", "HAL.dll", "ndis.sys", "other.dll", "NTOSKRNL.EXE"};
        const char *const lost[] = {"NoSuchName"};
        const char *path = i == 0 ? "/in/page.SYS" : "/in/page.dll";
        unsigned char *first = b + 0x200, *second = first + 20;
        int result;
        setup(&fs);
        string_file(&fs, "/in/dev.inf", i == 0 ? BASIC "CopyFiles=@page.SYS" N : BASIC "CopyFiles=@page.dll" N);
        image(b, 0, "test.sys", lost, 1, 0);
        put32(b + 0x98 + 96 + 12, 60);                          /* two modules and the end */
        memcpy(second, first, 20);
        put32((i == 5 ? second : first) + 12, 0x1060);          /* the last case names it second */
        put32((i == 5 ? second : first) + 16, 0x1070);          /* no function */
        strcpy((char *)b + 0x260, beside[i]);
        b[b[60] + 256U * b[61] + 24 + 68] = i == 3 ? 3 : 2;     /* the console, or a window */
        item(&fs, path, b, sizeof(b));
        result = run(&fs, NULL, &missing, COUNT(args), args);
        CHECK("a kernel driver with a user-mode subsystem has its missing functions listed",
              i == 4 ? result != 1 && (!missing || !*missing) && !fs.console[0] :
                       result == 1 && missing && !strcmp(missing, "test.sys!NoSuchName" N));
        InfConvFree(missing);
        clear(&fs);
    }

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

    image(b, 0, "cng.sys", bcrypt, 1, 0);
    for (i = 0; i < 3; ++i) {
        const char *os = i < 2 ? "w95" : "nt4";
        setup(&fs);
        if (i < 2) {
            fs.system = "w95";
            fs.build = i == 0 ? 950 : 1212;
        }
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        CHECK("I8 RDCCNG requires the WDM 6.00 level",
              target(&fs, os, "x86") == 3 &&
              strstr(report(&fs), "I8 WinWDM option: cng.sys!BCryptEncrypt | WDM 6.00 level" N) &&
              strstr(fs.console, "I8 WinWDM option required: cng.sys!BCryptEncrypt" N));
        clear(&fs);
    }

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    image(b, 0, "cng.sys", bcrypt, COUNT(bcrypt), 0);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    CHECK("I8 RDCCNG has no BCryptGenRandom export",
          target(&fs, "nt4", "x86") == 1 &&
          strstr(report(&fs), "I8 missing: cng.sys!BCryptGenRandom" N));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
    item(&fs, "/in/driver.sys", b, sizeof(b));
    target(&fs, "w98se", "x86");
    CHECK("I8 CNG needs the WDM 6.00 option on 98 SE",
          strstr(report(&fs), "I8 WinWDM option required: cng.sys!BCryptEncrypt" N));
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

static void wdm600_import_names(void)
{
    const char *const names[] = {
        "KeRegisterBugCheckReasonCallback", "KeDeregisterBugCheckReasonCallback", "ZwDeviceIoControlFile"
    };
    const char *const systems[] = { "nt4", "w95" };
    unsigned char image_bytes[1536];
    char line[128];
    size_t i, j;
    Fs fs;

    image(image_bytes, 0, "ntoskrnl.exe", names, COUNT(names), 0);
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@intel.sys" N);
        item(&fs, "/in/intel.sys", image_bytes, sizeof(image_bytes));
        CHECK(systems[i], target(&fs, systems[i], "x86") == 3);
        for (j = 0; j < COUNT(names) - 1; ++j) {
            sprintf(line, "I8 WinWDM option: ntoskrnl.exe!%s | WDM 6.00 level" N, names[j]);
            CHECK(names[j], strstr(report(&fs), line));
        }
        CHECK(systems[i], occurrences(report(&fs), "I8 missing:") == 0);
        CHECK(names[2], strstr(report(&fs), i == 0 ?
              "I2 native: ntoskrnl.exe!ZwDeviceIoControlFile" N :
              "I8 WinWDM option: ntoskrnl.exe!ZwDeviceIoControlFile | WDM 6.00 level" N));
        clear(&fs);
    }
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

static void athr_import_names(void)
{
    const char *const kernel_names[] = {
        "_allshl", "_allmul", "_aulldiv", "_aullshr", "_aullrem", "_chkstk",
        "KeInitializeGuardedMutex", "KeAcquireGuardedMutex", "KeReleaseGuardedMutex",
        "KeTryToAcquireGuardedMutex", "KeNoSuchCall"
    };
    const char *const early[] = {
        "ZwCreateSection", "MmMapViewInSystemSpace", "MmUnmapViewInSystemSpace",
        "MmMapViewInSessionSpace", "MmUnmapViewInSessionSpace",
        "MmMapVideoDisplay", "MmUnmapVideoDisplay", "ExfInterlockedCompareExchange64",
        "RtlWalkFrameChain", "MmBadPointer"
    };
    const char *const conditional[] = {
        "KeSaveFloatingPointState", "KeRestoreFloatingPointState"
    };
    /* Record 0178: reported and continued on Windows 95 too. */
    const char *const served[] = { "RtlAssert" };
    const char *const guard_option = "I8 WinWDM option: ntoskrnl.exe!%s | WDM 6.00 level" N;
    const char *const input = BASIC "CopyFiles=@athr.sys" N;
    unsigned char b[1536];
    char line[128];
    size_t i, j;
    Fs fs;

    for (i = 0; i < 2; ++i) {
        setup(&fs);
        fs.system = "w95";
        fs.build = i == 0 ? 950 : 1212;
        string_file(&fs, "/in/dev.inf", input);
        image(b, 0, "ntoskrnl.exe", kernel_names, COUNT(kernel_names) - 1, 0);
        item(&fs, "/in/athr.sys", b, sizeof(b));
        CHECK("athr on Windows 95 needs the WDM 6.00 option",
              target(&fs, "w95", "x86") == 3 &&
              strstr(report(&fs), i == 0 ? "I2 Windows 95 catalog profile: retail" :
                                           "I2 Windows 95 catalog profile: OSR2") &&
              !strstr(report(&fs), "I8 missing:") && !strstr(report(&fs), "I8 not checked:"));
        for (j = 0; j < 6; ++j) {
            sprintf(line, "I2 WinWDM: ntoskrnl.exe!%s" N, kernel_names[j]);
            CHECK(kernel_names[j], strstr(report(&fs), line));
        }
        for (; j < COUNT(kernel_names) - 1; ++j) {
            sprintf(line, guard_option, kernel_names[j]);
            CHECK(kernel_names[j], strstr(report(&fs), line));
        }
        clear(&fs);

        setup(&fs);
        fs.system = "w95";
        fs.build = i == 0 ? 950 : 1212;
        string_file(&fs, "/in/dev.inf", input);
        image(b, 0, "ntoskrnl.exe", kernel_names, COUNT(kernel_names), 0);
        item(&fs, "/in/athr.sys", b, sizeof(b));
        CHECK("athr on Windows 95 still reports an unknown import missing",
              target(&fs, "w95", "x86") == 1 &&
              strstr(report(&fs), "I8 missing: ntoskrnl.exe!KeNoSuchCall" N));
        clear(&fs);

        setup(&fs);
        fs.system = "w95";
        fs.build = i == 0 ? 950 : 1212;
        string_file(&fs, "/in/dev.inf", input);
        image(b, 0, "ntoskrnl.exe", early, COUNT(early), 0);
        item(&fs, "/in/athr.sys", b, sizeof(b));
        CHECK("Windows 95 imports served before the refusal table",
              target(&fs, "w95", "x86") == 3 &&
              !strstr(report(&fs), "I8 missing:") && !strstr(report(&fs), "I8 not checked:") &&
              strstr(report(&fs), "I8 WinWDM option: ntoskrnl.exe!RtlWalkFrameChain | WDM 6.00 option and the narrowed SEH setup" N) &&
              strstr(report(&fs), "I8 WinWDM option: ntoskrnl.exe!ExfInterlockedCompareExchange64 | conditional on a CPU with CMPXCHG8B" N) &&
              strstr(report(&fs), "I8 WinWDM option: ntoskrnl.exe!MmBadPointer | WDM 6.00 level and a successful address reservation" N));
        for (j = 0; j < COUNT(early) - 3; ++j) {
            sprintf(line, "I2 WinWDM: ntoskrnl.exe!%s" N, early[j]);
            CHECK(early[j], strstr(report(&fs), line));
        }
        clear(&fs);

        setup(&fs);
        fs.system = "w95";
        fs.build = i == 0 ? 950 : 1212;
        string_file(&fs, "/in/dev.inf", input);
        image(b, 0, "ntoskrnl.exe", conditional, COUNT(conditional), 0);
        item(&fs, "/in/athr.sys", b, sizeof(b));
        /* Record 0184: the pair is bound, served at DISPATCH_LEVEL only. */
        CHECK("Windows 95 gives the floating-point pair its condition",
              target(&fs, "w95", "x86") == 3 && !strstr(report(&fs), "I8 missing:") &&
              strstr(report(&fs), "I8 WinWDM option: ntoskrnl.exe!KeSaveFloatingPointState | served at DISPATCH_LEVEL only, with an x87 and CPUID" N) &&
              strstr(report(&fs), "I8 WinWDM option: ntoskrnl.exe!KeRestoreFloatingPointState | served at DISPATCH_LEVEL only, with an x87 and CPUID" N));
        clear(&fs);

        setup(&fs);
        fs.system = "w95";
        fs.build = i == 0 ? 950 : 1212;
        string_file(&fs, "/in/dev.inf", input);
        image(b, 0, "ntoskrnl.exe", served, COUNT(served), 0);
        item(&fs, "/in/athr.sys", b, sizeof(b));
        CHECK("Windows 95 serves RtlAssert in both profiles",
              target(&fs, "w95", "x86") == 0 &&
              strstr(report(&fs), "I2 WinWDM: ntoskrnl.exe!RtlAssert" N) &&
              !strstr(report(&fs), "I8 missing:"));
        clear(&fs);
    }

    image(b, 0, "ntoskrnl.exe", kernel_names, COUNT(kernel_names) - 1, 0);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/athr.sys", b, sizeof(b));
    CHECK("98 SE needs WDM 6.00 and reports unsupplied kernel imports missing",
          target(&fs, "w98se", "x86") == 1 &&
          strstr(report(&fs), "I8 missing: ntoskrnl.exe!_chkstk" N));
    for (j = 6; j < COUNT(kernel_names) - 1; ++j) {
        sprintf(line, guard_option, kernel_names[j]);
        CHECK(kernel_names[j], strstr(report(&fs), line));
    }
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/athr.sys", b, sizeof(b));
    CHECK("athr on NT 4.0 needs the WDM 6.00 option",
          target(&fs, "nt4", "x86") == 3 &&
          !strstr(report(&fs), "I8 missing:") && !strstr(report(&fs), "I8 not checked:"));
    for (j = 6; j < COUNT(kernel_names) - 1; ++j) {
        sprintf(line, guard_option, kernel_names[j]);
        CHECK(kernel_names[j], strstr(report(&fs), line));
    }
    clear(&fs);
}

/* Record 0178: a 98 WDM audio INF (NTMPDriver in its AddReg, DevLoader and
 * WinMM from wdmaudio.inf) converted for Windows 95, and the PortCls and KS
 * names WDMHOST.SYS serves on NT 4.0. */
static void wdm_audio_98_inf(void)
{
    static const char input[] =
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "ClassGUID={4d36e96c-e325-11ce-bfc1-08002be10318}" N
        "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N
        "[HDA]" N "AlsoInstall=KS.Registration(ks.inf),WDMAUDIO.Registration(wdmaudio.inf)" N
        "CopyFiles=Files" N "AddReg=Reg" N
        "[Reg]" N "HKR,,AssociatedFilters,,\"wdmaud,swmidi,redbook\"" N
        "HKR,,Driver,,hda.sys" N "HKR,,NTMPDriver,,\"hda.sys,sbemul.sys\"" N
        "HKR,Drivers,SubClasses,,\"wave,midi,mixer\"" N
        "HKR,Drivers\\wave\\wdmaud.drv, Driver,,wdmaud.drv" N
        "HKR,Drivers\\mixer\\wdmaud.drv,Description,,HD" N
        "HKR,Settings,UseSPDIF,0x00010001,1" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N;
    static const char *const portcls[] = { "PcNewPort", "PcRegisterSubdevice", "PcNewServiceGroup" };
    static const char *const ks[] = { "KsAcquireControl" };
    unsigned char b[1536];
    Fs fs;
    size_t i;

    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    image(b, 0, NULL, NULL, 0, 0);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b 98 audio INF gets the Windows 95 loader",
          occurrences(inf(&fs), "HKR,,DevLoader,,*WDMKIT" N) == 1 &&
          strstr(report(&fs), "W9a [") != NULL);
    CHECK("W9b one image in NTMPDriver",
          occurrences(inf(&fs), "HKR,,NTMPDriver,,hda.sys" N) == 2 &&
          !strstr(inf(&fs), "sbemul") &&
          strstr(report(&fs), "W9b [Reg] HKR,,NTMPDriver,,\"hda.sys,sbemul.sys\" -> HKR,,NTMPDriver,,hda.sys"));
    CHECK("W9b 98 WinMM keys dropped",
          !strstr(inf(&fs), "wdmaud") && !strstr(inf(&fs), "SubClasses") &&
          !strstr(inf(&fs), "AssociatedFilters") &&
          occurrences(report(&fs), "W9b [Reg] HKR,Drivers") == 3);
    CHECK("W7 ks.inf and wdmaudio.inf AlsoInstall dropped on 95",
          !strstr(inf(&fs), "AlsoInstall") && !strstr(inf(&fs), "ks.inf") &&
          strstr(report(&fs), "W7 [HDA] AlsoInstall=") != NULL);
    CHECK("W9b keeps the driver's own values, in W10's form",
          strstr(inf(&fs), "HKR,,Driver,,hda.sys" N) &&
          strstr(inf(&fs), "HKR,Settings,UseSPDIF,0x00000001,01,00,00,00" N));
    clear(&fs);

    /* An update that puts the driver only over the one that is there
     * (COPYFLG_REPLACEONLY), from a list of any suffix: the loader still. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N
        "[HDA]" N "CopyFiles=Files.NTamd64" N "AddReg=Reg" N "[Reg]" N "HKR,,DevLoader,,*ntkern" N "HKR,,NTMPDriver,,hda.sys" N
        "[DestinationDirs]" N "Files.NTamd64=10,system32\\drivers" N "[Files.NTamd64]" N "hda.sys,,,0x400" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b an update of the driver keeps the Windows 95 loader",
          occurrences(inf(&fs), "HKR,,DevLoader,,*WDMKIT" N) == 1 && !strstr(inf(&fs), "*ntkern"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w98se", "x86");
    CHECK("98 SE keeps the 98 audio route",
          strstr(inf(&fs), "AlsoInstall=KS.Registration(ks.inf),WDMAUDIO.Registration(wdmaudio.inf)") &&
          strstr(inf(&fs), "HKR,,NTMPDriver,,\"hda.sys,sbemul.sys\"") &&
          strstr(inf(&fs), "wdmaud.drv") && !strstr(inf(&fs), "DevLoader") &&
          !strstr(report(&fs), "W9b"));
    clear(&fs);

    /* On NT the image NTMPDriver names gets the W16 step where the INF has
     * no service. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 an INF with NTMPDriver alone gets the HOSTCTL step",
          occurrences(report(&fs), "W16 HOSTCTL install hda hda.sys /inf dev.inf" N) == 1);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=Renamed" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,out.sys" N
        "[Renamed]" N "out.sys,hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "nt351", "x86");
    CHECK("W16 a file under another name is copied to the driver's name first",
          strstr(report(&fs), "W16 COPY hda.sys out.sys" N) &&
          strstr(report(&fs), "W16 HOSTCTL install out out.sys /inf dev.inf" N) != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[SourceDisksNames]" N "1=Disk,,," N "[SourceDisksFiles]" N "hda.sys=1,audio" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=Files" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Files]" N "hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/audio/hda.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 the HOSTCTL step names the file's folder in the package",
          strstr(report(&fs), "W16 HOSTCTL install hda audio\\hda.sys /inf dev.inf" N) != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "[A]" N "CopyFiles=Files" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[B]" N "CopyFiles=Files" N "AddReg=RB" N "[RB]" N "HKR,,NTMPDriver,,two.sys" N
        "[Files]" N "hda.sys" N "two.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    item(&fs, "/in/two.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 an INF with two drivers says to convert each device alone",
          strstr(report(&fs), "W16 this INF names more than one driver; convert each device alone (/device), "
                 "since HOSTCTL gives a driver every hardware ID of its INF: two.sys" N) != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "[A]" N "CopyFiles=Files" N "[A.Services]" N "AddService=One,2,One.Service" N
        "[One.Service]" N "ServiceBinary=%12%\\one.sys" N
        "[B]" N "CopyFiles=Files" N "AddReg=RB" N "[RB]" N "HKR,,NTMPDriver,,two&half.sys" N
        "[Files]" N "one.sys" N "two&half.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/one.sys", b, sizeof(b));
    item(&fs, "/in/two&half.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 two drivers of two names are not reported as one name", !strstr(report(&fs), "drivers of one name"));
    CHECK("W16 a service and an NTMPDriver image count as two drivers",
          strstr(report(&fs), "since HOSTCTL gives a driver every hardware ID of its INF: two&half.sys" N) != NULL);
    CHECK("W16 no percent sign is reported where there is none", !strstr(report(&fs), "percent sign"));
    CHECK("W16 a sign of the command processor is quoted",
          strstr(report(&fs), "W16 HOSTCTL install \"two&half\" \"two&half.sys\" /inf dev.inf" N) != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "[A]" N "CopyFiles=FA" N "AddReg=RA" N "[FA]" N "hda.sys,one.sys" N
        "[B]" N "CopyFiles=FB" N "AddReg=RA" N "[FB]" N "hda.sys,two.sys" N
        "[RA]" N "HKR,,NTMPDriver,,hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/one.sy_", b, sizeof(b));
    item(&fs, "/in/two.sy_", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 two compressed sources of one name are two drivers",
          strstr(report(&fs), "since HOSTCTL gives a driver every hardware ID of its INF: two.sy_" N) != NULL);
    CHECK("W16 two drivers of one name are reported",
          strstr(report(&fs), "W16 two files of this package are drivers of one name; "
                 "Windows NT can host only one of them: two.sy_" N) != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "[A]" N "CopyFiles=FA" N "AddReg=RA" N "[FA]" N "one.sys,hda.sys" N "[RA]" N "HKR,,NTMPDriver,,one.sys" N
        "[B]" N "CopyFiles=FB" N "AddReg=RB" N "[FB]" N "two.sys,hda.sys" N "[RB]" N "HKR,,NTMPDriver,,two.sys" N
        "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 one file under two driver names is two drivers",
          strstr(report(&fs), "W16 this INF names more than one driver") != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[Decoy]" N "CopyFiles=FD" N "[FD]" N "hda.sys,other.sy_" N
        "[A]" N "AlsoInstall=More(dev.inf)" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[More]" N "CopyFiles=FA" N "[FA]" N "hda.sys" N
        "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/hda.sy_", b, sizeof(b));
    item(&fs, "/in/other.sy_", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a file only an AlsoInstall section copies is found",
          strstr(report(&fs), "W16 EXPAND hda.sy_ hda.sys" N) != NULL);
    CHECK("W16 a section AlsoInstall does not reach names no source",
          !strstr(report(&fs), "W16 EXPAND other.sy_"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[Decoy]" N "CopyFiles=FD" N "[FD]" N "hda.sys" N
        "[A]" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a driver the device's section does not copy gets no step",
          !strstr(report(&fs), "W16 HOSTCTL install") &&
          strstr(report(&fs), "no HOSTCTL step is given: hda.sys" N));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "[A]" N "CopyFiles=FA" N "AddReg=RA" N "[FA]" N "hda.sys" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[B]" N "AddReg=RB" N "[RB]" N "HKR,,NTMPDriver,,other.sys" N
        "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a second driver nothing copies is still a second driver",
          strstr(report(&fs), "W16 HOSTCTL install hda hda.sys /inf dev.inf") &&
          strstr(report(&fs), "W16 this INF names more than one driver"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=FA" N "[FA]" N "hda.sys,hda.sy_" N
        "[A.Services]" N "AddService=Hd,2,Hd.Service" N "[Hd.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/hda.sy_", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a service's compressed file is expanded first",
          strstr(report(&fs), "W16 EXPAND hda.sy_ hda.sys" N) &&
          strstr(report(&fs), "W16 HOSTCTL install Hd hda.sys /inf dev.inf"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "AlsoInstall=More(dev.inf)" N "[More]" N "CopyFiles=FA" N "[FA]" N "hda.sys,hda.sy_" N
        "[A.Services]" N "AddService=Hd,2,Hd.Service" N "[Hd.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/hda.sy_", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a service's file only an AlsoInstall section copies is found",
          strstr(report(&fs), "W16 EXPAND hda.sy_ hda.sys" N) != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "AlsoInstall=Side(dev.inf),More(dev.inf)" N "[Side]" N "CopyFiles=FS" N "[FS]" N "hda.sys,stub.sys" N
        "[More]" N "CopyFiles=FA" N "[FA]" N "hda.sys,real.sys" N
        "[A.Services]" N "AddService=Hd,2,Hd.Service" N "[Hd.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[DestinationDirs]" N "DefaultDestDir=10,system32\\.\\drivers" N "FS=10,side" N);
    item(&fs, "/in/stub.sys", b, sizeof(b));
    item(&fs, "/in/real.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 the copy into the drivers' folder is the driver",
          strstr(report(&fs), "W16 COPY real.sys hda.sys" N) && !strstr(report(&fs), "COPY stub.sys"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=FS,FA" N "[FS]" N "hda.sys,stub.sys" N "[FA]" N "hda.sys,real.sys" N
        "[A.Services]" N "AddService=Hd,2,Hd.Service" N "[Hd.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[DestinationDirs]" N "FA=12" N "FS=11" N);
    item(&fs, "/in/stub.sys", b, sizeof(b));
    item(&fs, "/in/real.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a copy into another folder of the system is not the driver",
          strstr(report(&fs), "W16 COPY real.sys hda.sys" N) && !strstr(report(&fs), "COPY stub.sys"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=FA" N "[FA]" N "hda.sys,real.sys" N
        "[A.Services]" N "AddService=Hd,2,Hd.Service" N "[Hd.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[DestinationDirs]" N "FA=12" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    item(&fs, "/in/real.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a renamed driver does not replace the package's own file of that name",
          strstr(report(&fs), "W16 MD HOSTED" N) && strstr(report(&fs), "W16 COPY real.sys HOSTED\\hda.sys" N) &&
          strstr(report(&fs), "W16 HOSTCTL install Hd HOSTED\\hda.sys /inf dev.inf"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=FA" N "[FA]" N "hda.sys,real.sys" N
        "[A.Services]" N "AddService=Hd,2,Hd.Service" N "[Hd.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[DestinationDirs]" N "FA=12" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    item(&fs, "/in/HOSTED/hda.sys", b, sizeof(b));
    item(&fs, "/in/HOSTED1", b, sizeof(b));
    item(&fs, "/in/real.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 nor one in the folder HOSTED",
          strstr(report(&fs), "W16 MD HOSTED2" N) && strstr(report(&fs), "W16 COPY real.sys HOSTED2\\hda.sys" N));
    clear(&fs);
    /* One file in the top folder and another of its name below it; then one
     * file by both ways of naming it. */
    for (i = 0; i < 2; ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf", !i ?
            "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
            "[SourceDisksNames]" N "1=Disk,,," N "[SourceDisksFiles]" N "hda.sys=1" N "low.sys=1,audio" N
            "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
            "[A]" N "CopyFiles=FA" N "[A.Services]" N "AddService=One,2,One.Service" N
            "[One.Service]" N "ServiceBinary=%12%\\hda.sys" N "[FA]" N "hda.sys" N
            "[B]" N "CopyFiles=FB" N "AddReg=RB" N "[FB]" N "hda.sys,%from%" N
            "[RB]" N "HKR,,NTMPDriver,,hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N
            "[Strings]" N "from=low.sys" N :
            "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
            "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
            "[A]" N "CopyFiles=FA" N "[A.Services]" N "AddService=%name%,2,One.Service" N
            "[One.Service]" N "ServiceBinary=%12%\\hda.sys" N "[FA]" N "hda.sys" N
            "[Strings]" N "name=hda" N
            "[B]" N "CopyFiles=FA" N "AddReg=RB" N
            "[RB]" N "HKR,,NTMPDriver,,hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
        item(&fs, "/in/hda.sys", b, sizeof(b));
        item(&fs, "/in/audio/low.sys", b, sizeof(b));
        target(&fs, "nt4", "x86");
        CHECK("W16 two files are two drivers, and one file named twice is one",
              (strstr(report(&fs), "W16 this INF names more than one driver") == NULL) == (i == 1));
        clear(&fs);
    }
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "[A]" N "CopyFiles=FA" N "[A.Services]" N "AddService=One,2,One.Service" N
        "[One.Service]" N "ServiceBinary=%12%\\hda.sys" N "[FA]" N "hda.sys" N
        "[B]" N "CopyFiles=FA" N "[B.Services]" N "AddService=Two,2,One.Service" N
        "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 one file under two service names is reported",
          strstr(report(&fs), "W16 this INF names more than one driver") != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "B=B,PCI\\VEN_1234&DEV_0001" N "A=A,PCI\\VEN_1234&DEV_0002" N
        "C=C,PCI\\VEN_1234&DEV_0003" N
        "[A]" N "CopyFiles=FA" N "AddReg=RA" N "[FA]" N "a.sys" N "[RA]" N "HKR,,NTMPDriver,,a.sys" N
        "[B]" N "CopyFiles=FB" N "AddReg=RS" N "[FB]" N "shared.sys,b.sys" N "[RS]" N "HKR,,NTMPDriver,,shared.sys" N
        "[C]" N "CopyFiles=FC" N "AddReg=RS" N "[FC]" N "shared.sys,c.sys" N
        "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/a.sys", b, sizeof(b));
    item(&fs, "/in/b.sys", b, sizeof(b));
    item(&fs, "/in/c.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a name an earlier driver has is reported",
          strstr(report(&fs), "W16 two files of this package are drivers of one name; "
                 "Windows NT can host only one of them: c.sys" N) != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[SourceDisksNames]" N "1=Disk,,," N "[SourceDisksFiles]" N "hda.sys=1,%%temp%%" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=Files" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Files]" N "hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/%temp%/hda.sy_", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a folder with a percent sign is reported",
          strstr(report(&fs), "W16 EXPAND \"%temp%\\hda.sy_\" hda.sys" N) &&
          strstr(report(&fs), "W16 the command processor changes a name with a percent sign") != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/hd%os%.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=Files" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Files]" N "hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 a name with a percent sign is reported",
          strstr(report(&fs), "W16 the command processor changes a name with a percent sign") != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/HD Audio.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=Files" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,\"HD Audio.sys\"" N
        "[Files]" N "\"HD Audio.sys\"" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/HD Audio.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    CHECK("W16 every name with a blank is quoted",
          strstr(report(&fs), "W16 HOSTCTL install \"HD Audio\" \"HD Audio.sys\" /inf \"HD Audio.inf\"" N) != NULL);
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[SourceDisksNames]" N "1=Disk,drv.cab,," N "[SourceDisksFiles]" N "hda.sys=1" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
        "[A]" N "CopyFiles=Files" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Files]" N "hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
    item(&fs, "/in/drv.cab", "MSCF....", 8);
    target(&fs, "nt4", "x86");
    CHECK("W16 a cabinet's member is named for extraction",
          strstr(report(&fs), "W16 the driver is in a cabinet; extract it into the converted folder first: hda.sys" N) &&
          strstr(report(&fs), "W16 HOSTCTL install hda hda.sys /inf dev.inf" N));
    clear(&fs);
    for (i = 0; i < 2; ++i) {
        setup(&fs);
        string_file(&fs, "/in/dev.inf",
            "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
            "[SourceDisksNames]" N "1=Disk,,," N "[SourceDisksFiles]" N "hda.sys=1,\"audio files\"" N
            "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N
            "[A]" N "CopyFiles=Files" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
            "[Files]" N "hda.sys" N "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N);
        item(&fs, i ? "/in/audio files/hda.sy_" : "/in/audio files/hda.sys", b, sizeof(b));
        target(&fs, "nt4", "x86");
        if (!i)
            CHECK("W16 a path with a blank is quoted",
                  strstr(report(&fs), "W16 HOSTCTL install hda \"audio files\\hda.sys\" /inf dev.inf" N) != NULL);
        else
            CHECK("W16 a compressed file is expanded first",
                  strstr(report(&fs), "W16 EXPAND \"audio files\\hda.sy_\" hda.sys" N) != NULL &&
                  strstr(report(&fs), "W16 HOSTCTL install hda hda.sys /inf dev.inf" N) != NULL);
        clear(&fs);
    }
    setup(&fs);
    string_file(&fs, "/in/dev.inf", input);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w2k", "x86");
    CHECK("W16 no HOSTCTL step on Windows 2000", !strstr(report(&fs), "HOSTCTL install"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N
        "[HDA]" N "AlsoInstall=Own.Reg(own.inf),KS.Registration(ks.inf)" N
        "CopyFiles=Files" N "AddReg=Reg" N
        "[Reg]" N "HKR,,DevLoader,,*WDMKIT" N "HKR,,NTMPDriver,,hda.sys" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b an INF that names its loader keeps it alone",
          occurrences(inf(&fs), "DevLoader") == 1 && !strstr(report(&fs), "W9a [") &&
          !strstr(report(&fs), "W9b"));
    CHECK("W7 an INF that names *WDMKIT keeps its AlsoInstall",
          strstr(inf(&fs), "AlsoInstall=Own.Reg(own.inf),KS.Registration(ks.inf)" N) &&
          !strstr(report(&fs), "W7 [HDA] AlsoInstall"));
    clear(&fs);

    /* A .Services image beside a 9x NTMPDriver and a 98 DevLoader: the
     * 9x registration's image wins, the 98 loader goes. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N
        "[HDA]" N "AlsoInstall=Own.Reg(own.inf),KS.Registration(ks.inf)" N "CopyFiles=Files" N "AddReg=RegA" N "AddReg=RegB" N
        "[HDA.Services]" N "AddService=Other,2,Other.Service" N
        "[Other.Service]" N "ServiceBinary=%12%\\other.sys" N
        "[RegA]" N "HKR,,DevLoader,,*ntkern" N "HKR,,NTMPDriver,,%drv%" N
        "HKR,Drivers,SubClasses,,\"wave,mixer\"" N
        "[RegB]" N "HKR,Drivers\\wave\\wdmaud.drv,Driver,,wdmaud.drv" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N
        "[Strings]" N "drv=\"hda.sys,sbemul.sys\"" N);
    image(b, 0, NULL, NULL, 0, 0);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b NTMPDriver's image over the service's",
          occurrences(inf(&fs), "DevLoader") == 1 && strstr(inf(&fs), "HKR,,DevLoader,,*WDMKIT" N) &&
          !strstr(inf(&fs), "*ntkern") && !strstr(inf(&fs), "other.sys" N) &&
          occurrences(inf(&fs), "HKR,,NTMPDriver,,hda.sys" N) == 2 &&
          strstr(report(&fs), "W9b NTMPDriver's image used, not the service's: hda.sys"));
    CHECK("W7 another AlsoInstall entry kept on the route",
          strstr(inf(&fs), "AlsoInstall = Own.Reg(own.inf)" N) && !strstr(inf(&fs), "ks.inf"));
    CHECK("W9b SubClasses and WDMAUD keys in separate AddReg sections",
          !strstr(inf(&fs), "SubClasses") && !strstr(inf(&fs), "wdmaud"));
    clear(&fs);

    /* An AddReg section shared with an install section off the route is
     * written as it stands; another WinMM driver keeps SubClasses. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N
        "Stub=Stub,*CTL0051" N
        "[HDA]" N "CopyFiles=Files" N "AddReg=Common,Reg" N
        "[Stub]" N "AddReg=Common" N
        "[Common]" N "HKR,,AssociatedFilters,,\"wdmaud,redbook\"" N
        "[Reg]" N "HKR,,NTMPDriver,,hdaudiodriver.sys" N
        "HKR,Drivers,SubClasses,,\"wave,mixer\"" N
        "HKR,Drivers\\wave\\vendor.drv,Driver,,vendor.drv" N
        "HKR,Drivers\\mixer\\wdmaud.drv,Driver,,wdmaud.drv" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hdaudiodriver.sys" N);
    item(&fs, "/in/hdaudiodriver.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b shared AddReg section written as it stands",
          strstr(inf(&fs), "HKR,,AssociatedFilters,,\"wdmaud,redbook\"" N) &&
          strstr(report(&fs), "W9b AddReg shared with an install section off the hosted audio route, "
                 "written as it stands: Common"));
    CHECK("W9b another WinMM driver keeps SubClasses",
          strstr(inf(&fs), "HKR,Drivers,SubClasses,,\"wave,mixer\"" N) &&
          strstr(inf(&fs), "vendor.drv") && !strstr(inf(&fs), "wdmaud.drv") &&
          strstr(report(&fs), "W9b SubClasses kept for another WinMM driver"));
    CHECK("W9b NTMPDriver and the copied file agree in 8.3",
          strstr(inf(&fs), "HKR,,NTMPDriver,,HDAUDIOD.SYS" N) &&
          occurrences(inf(&fs), "NTMPDriver,,HDAUDIOD.SYS" N) == 2 &&
          strstr(inf(&fs), "[Files]" N "HDAUDIOD.SYS" N) != NULL);
    CHECK("W9b off-route install section keeps its own lines",
          strstr(inf(&fs), "[Stub]") != NULL && !strstr(report(&fs), "W7 [Stub]"));
    clear(&fs);

    /* An INF's own *WDMKIT registration beside a .Services image, and an
     * AddReg section reached off the route through AlsoInstall. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N
        "Old=Legacy,*CTL7FFF" N
        "[HDA]" N "CopyFiles=Files" N "AddReg=Own" N
        "[HDA.Services]" N "AddService=Other,2,Other.Service" N
        "[Other.Service]" N "ServiceBinary=%12%\\other.sys" N
        "[Own]" N "HKR,,DevLoader,,*WDMKIT" N "HKR,,NTMPDriver,,hda.sys" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b an INF's own *WDMKIT registration over a .Services image",
          occurrences(inf(&fs), "DevLoader") == 1 && !strstr(inf(&fs), "other.sys" N) &&
          !strstr(report(&fs), "W9a [") &&
          strstr(report(&fs), "W9b the INF's own *WDMKIT registration kept: HDA"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N
        "Old=Legacy,*CTL7FFF" N
        "[HDA]" N "CopyFiles=Files" N "AddReg=Common,Reg" N
        "[Legacy]" N "AlsoInstall=Legacy.Extra" N
        "[Legacy.Extra]" N "AlsoInstall=Legacy.More(dev.inf)" N
        "[Legacy.More]" N "AddReg=Common" N "AlsoInstall=Legacy" N
        "[Common]" N "HKR,,AssociatedFilters,,\"wdmaud,redbook\"" N
        "[Reg]" N "HKR,,NTMPDriver,,hda.sys" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b an AddReg section reached through AlsoInstall written as it stands",
          strstr(inf(&fs), "HKR,,AssociatedFilters,,\"wdmaud,redbook\"" N) &&
          strstr(report(&fs), "W9b AddReg shared with an install section off the hosted audio route, "
                 "written as it stands: Common"));
    CHECK("an AlsoInstall entry qualified with the INF's own name keeps its section",
          strstr(inf(&fs), "AlsoInstall=Legacy.More(dev.inf)" N) && strstr(inf(&fs), "[Legacy.More]" N));
    clear(&fs);

    /* On 98 SE too, whose setup engine reads the entry. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "Old=Legacy,*CTL7FFF" N
        "[Legacy]" N "AlsoInstall=Legacy.More(dev.inf)" N
        "[Legacy.More]" N "AddReg=Common" N "[Common]" N "HKR,,Mark,,1" N);
    target(&fs, "w98se", "x86");
    CHECK("98 SE brings the section a qualified AlsoInstall entry names",
          strstr(inf(&fs), "AlsoInstall=Legacy.More(dev.inf)" N) && strstr(inf(&fs), "[Legacy.More]" N) &&
          strstr(inf(&fs), "HKR,,Mark,,1" N));
    clear(&fs);

    /* W19 shortens its header and the qualified and bare entries alike. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "Old=Legacy,*CTL7FFF" N
        "[Legacy]" N "AlsoInstall=Legacy.Section.With.A.Very.Long.Name(dev.inf),KS.Registration(ks.inf)" N
        "[Legacy.Section.With.A.Very.Long.Name]" N "AddReg=Common" N
        "AlsoInstall=Another.Section.With.A.Long.Name" N
        "[Another.Section.With.A.Long.Name]" N "AddReg=Common" N "[Common]" N "HKR,,Mark,,1" N);
    target(&fs, "w98se", "x86");
    {
        char qualified[96], bare[96];
        sprintf(qualified, "%s(dev.inf),", dp_name("Legacy.Section.With.A.Very.Long.Name", ".INFCONV.Section"));
        sprintf(bare, "%s" N, dp_name("Another.Section.With.A.Long.Name", ".INFCONV.Section"));
        CHECK("W19 a shortened section keeps its AlsoInstall entries",
              !strstr(inf(&fs), "Long.Name") && occurrences(inf(&fs), qualified) == 1 &&
              occurrences(inf(&fs), "KS.Registration(ks.inf)" N) == 1 && occurrences(inf(&fs), bare) == 1);
    }
    clear(&fs);

    /* A copy list whose source the package lacks; a binary NTMPDriver row
     * before the string that stands; a flags field over 32 bits and one
     * that is no number. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "C=C,PCI\\VEN_1234&DEV_0003" N "D=D,PCI\\VEN_1234&DEV_0004" N "E=E,PCI\\VEN_1234&DEV_0005" N
        "[A]" N "CopyFiles=Lost" N "AddReg=RA" N "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Lost]" N "hda.sys,missing.sys" N
        "[B]" N "CopyFiles=Files" N "AddReg=RB" N
        "[RB]" N "HKR,,NTMPDriver,1,\"AA,BB\"" N "HKR,,NTMPDriver,,hda.sys" N
        "[C]" N "CopyFiles=Files" N "AddReg=RC" N "[RC]" N "HKR,,NTMPDriver,0x100000000,hda.sys" N
        "[D]" N "CopyFiles=Files" N "AddReg=RD" N "[RD]" N "HKR,,NTMPDriver,0x0z,hda.sys" N
        "[E]" N "CopyFiles=Renamed" N "AddReg=RE" N "[RE]" N "HKR,,NTMPDriver,,out.sys" N
        "[Renamed]" N "out.sys,hda.sys" N
        "[DestinationDirs]" N "DefaultDestDir=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b an image whose source the package lacks gets no loader",
          !strstr(report(&fs), "W9a [A]") && strstr(report(&fs), "the section is left as written: A" N) &&
          occurrences(report(&fs), "missing.sys") == 1);
    CHECK("W9b a binary NTMPDriver row keeps its data",
          strstr(inf(&fs), "HKR,,NTMPDriver,1,\"AA,BB\"" N) && strstr(report(&fs), "W9a [B]"));
    CHECK("W9b a flags field over 32 bits names no image", !strstr(report(&fs), "W9a [C]"));
    CHECK("W9b a flags field that is no number names no image", !strstr(report(&fs), "W9a [D]"));
    CHECK("W9b an image copied under another name from the package gets the loader",
          strstr(report(&fs), "W9a [E]") != NULL);
    clear(&fs);

    /* The value the setup engine leaves: the last write, a no-clobber write
     * only where none stands, a deletion clearing it. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N "HE=Second,PCI\\VEN_8086&DEV_27D8" N
        "[HDA]" N "CopyFiles=Files" N "AddReg=First" N "AddReg=Last" N
        "[First]" N "HKR,,NTMPDriver,,wrong.sys" N
        "[Last]" N "HKR,,NTMPDriver,,hda.sys" N "HKR,,NTMPDriver,0x00000002,later.sys" N
        "[Second]" N "CopyFiles=Files" N "AddReg=Gone" N
        "[Gone]" N "HKR,,NTMPDriver,,hda.sys" N "HKR,,NTMPDriver,0x00000004" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b the loader names the image the last write leaves",
          occurrences(inf(&fs), "HKR,,DevLoader,,*WDMKIT" N) == 1 &&
          occurrences(inf(&fs), "HKR,,NTMPDriver,,hda.sys" N) == 3 &&
          strstr(report(&fs), "W9a [HDA]") != NULL && !strstr(report(&fs), "W9a [Second]"));
    clear(&fs);

    /* Another vendor's loader stays; a key-only row writes no value; an
     * image registered only through AlsoInstall still gets the loader. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=System" N
        "[Manufacturer]" N "V=M" N "[M]" N "Dev=Dev,PCI\\VEN_1234&DEV_0001" N
        "[Dev]" N "CopyFiles=Files" N "AddReg=Reg" N
        "[Reg]" N "HKR,,DevLoader,,*VENDOR" N "HKR,,NTMPDriver,,hda.sys" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b another vendor's loader kept",
          strstr(inf(&fs), "HKR,,DevLoader,,*VENDOR" N) && !strstr(inf(&fs), "*WDMKIT") &&
          strstr(report(&fs), "W9b another loader kept as written: *VENDOR"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N "HE=Via,PCI\\VEN_8086&DEV_27D8" N
        "[HDA]" N "CopyFiles=Files" N "AddReg=Reg" N
        "[Reg]" N "HKR,,NTMPDriver,,\"hda.sys,sbemul.sys\"" N "HKR,,NTMPDriver,0x00000010" N
        "[Via]" N "CopyFiles=Files" N "AlsoInstall=Via.Reg" N
        "[Via.Reg]" N "AddReg=Inherited" N
        "[Inherited]" N "HKR,,NTMPDriver,,hda.sys" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b a key-only row writes no value",
          strstr(report(&fs), "W9a [HDA]") != NULL && !strstr(inf(&fs), "sbemul"));
    CHECK("W9b an image registered only through AlsoInstall is left as written",
          !strstr(report(&fs), "W9a [Via]") &&
          strstr(report(&fs), "W9b NTMPDriver only through AlsoInstall, which Windows 95 does not read; "
                 "the section is left as written: Via"));
    clear(&fs);

    /* A loader name that only contains MMDEVLDR is another vendor's; a
     * vendor's loader beside a .Services image gets no second one; key-only
     * and overwrite-only rows; an inherited *WDMKIT is not applied on 95. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "C=C,PCI\\VEN_1234&DEV_0003" N "D=D,PCI\\VEN_1234&DEV_0004" N
        "[A]" N "CopyFiles=Files" N "AddReg=RA" N
        "[RA]" N "HKR,,DevLoader,,*VENDOR_MMDEVLDR" N "HKR,,NTMPDriver,,hda.sys" N
        "[B]" N "CopyFiles=Files" N "AddReg=RB" N
        "[B.Services]" N "AddService=Bs,2,Bs.Service" N "[Bs.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[RB]" N "HKR,,DevLoader,,*VENDOR" N "HKR,,NTMPDriver,,hda.sys" N
        "[C]" N "CopyFiles=Files" N "AddReg=RC" N
        "[RC]" N "HKR,,NTMPDriver,,hda.sys" N "HKR,,NTMPDriver,0x00002000" N
        "HKR,,DevLoader,0x00000020,*VENDOR" N
        "[D]" N "CopyFiles=Files" N "AlsoInstall=D.Extra" N
        "[D.Services]" N "AddService=Ds,2,Ds.Service" N "[Ds.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[D.Extra]" N "AddReg=RD" N
        "[RD]" N "HKR,,DevLoader,,*WDMKIT" N "HKR,,NTMPDriver,,hda.sys" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b a loader name containing MMDEVLDR is another vendor's",
          strstr(inf(&fs), "HKR,,DevLoader,,*VENDOR_MMDEVLDR" N) && !strstr(report(&fs), "W9a [A]"));
    CHECK("W9b a vendor's loader beside a .Services image gets no second registration",
          strstr(inf(&fs), "HKR,,DevLoader,,*VENDOR" N) && !strstr(report(&fs), "W9a [B]"));
    CHECK("W9b key-only-common and overwrite-only rows",
          strstr(report(&fs), "W9a [C]") != NULL);
    CHECK("W9b a service image the section copies itself keeps its loader",
          strstr(report(&fs), "W9a [D]") && strstr(report(&fs), "the section is left as written: D" N) &&
          occurrences(inf(&fs), "HKR,,DevLoader,,*WDMKIT" N) == 3);
    clear(&fs);

    /* A bare MMDEVLDR is not 98's loader name; a vendor's loader with
     * no NTMPDriver and a .Services image; an AddReg section that another
     * device deletes through DelReg is shared; one shared only with an NT
     * install section is still rewritten. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "B=B,PCI\\VEN_1234&DEV_0002" N
        "C=C,PCI\\VEN_1234&DEV_0003" N "E=E,PCI\\VEN_1234&DEV_0005" N "F=F,PCI\\VEN_1234&DEV_0006" N
        "[A]" N "CopyFiles=Files" N "AddReg=RA" N
        "[RA]" N "HKR,,DevLoader,,mmdevldr" N "HKR,,NTMPDriver,,hda.sys" N
        "[B]" N "CopyFiles=Files" N "AddReg=RB" N
        "[B.Services]" N "AddService=Bs,2,Bs.Service" N "[Bs.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[RB]" N "HKR,,DevLoader,,*VENDOR" N
        "[C]" N "CopyFiles=Files" N "AddReg=Shared,RC" N
        "[RC]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Shared]" N "HKR,Drivers\\wave\\wdmaud.drv,Driver,,wdmaud.drv" N
        "[E]" N "CopyFiles=Files" N "DelReg=Shared" N
        "[F]" N "CopyFiles=Files" N "AddReg=NtShared,RF" N
        "[F.NT]" N "CopyFiles=Files" N "AddReg=NtShared" N
        "[RF]" N "HKR,,NTMPDriver,,hda.sys" N
        "[NtShared]" N "HKR,Drivers\\midi\\wdmaud.drv,Driver,,wdmaud.drv" N
        "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b a bare mmdevldr is another vendor's loader",
          strstr(inf(&fs), "HKR,,DevLoader,,mmdevldr" N) && !strstr(report(&fs), "W9a [A]"));
    CHECK("W9b a vendor's loader with no NTMPDriver keeps a .Services image unregistered",
          strstr(inf(&fs), "HKR,,DevLoader,,*VENDOR" N) && !strstr(report(&fs), "W9a [B]"));
    CHECK("W9b an AddReg section another device deletes is shared",
          strstr(inf(&fs), "HKR,Drivers\\wave\\wdmaud.drv,Driver,,wdmaud.drv" N) &&
          strstr(report(&fs), "written as it stands: Shared"));
    CHECK("W9b an AddReg section shared only with an NT section is rewritten",
          !strstr(inf(&fs), "HKR,Drivers\\midi\\wdmaud.drv") && strstr(report(&fs), "W9a [F]"));
    clear(&fs);

    /* An NT section the converter chooses for 95 is a consumer; non-string
     * NTMPDriver data names no image. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf",
        "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
        "[Manufacturer]" N "V=M" N "[M]" N "A=A,PCI\\VEN_1234&DEV_0001" N "Nat=Native,PCI\\VEN_1234&DEV_0002" N
        "B=B,PCI\\VEN_1234&DEV_0003" N "S=S,PCI\\VEN_1234&DEV_0004" N "X=X,PCI\\VEN_1234&DEV_0005" N
        "P=P,PCI\\VEN_1234&DEV_0006" N "O=O,PCI\\VEN_1234&DEV_0007" N "Z=Z,PCI\\VEN_1234&DEV_0008" N
        "Y=Y,PCI\\VEN_1234&DEV_0009" N
        "U=U,PCI\\VEN_1234&DEV_000A" N
        "V=V,PCI\\VEN_1234&DEV_000B" N "T=T,PCI\\VEN_1234&DEV_000C" N
        "[V]" N "CopyFiles=@WdfCoInstaller01011.dll" N "CopyFiles=Files" N "AddReg=RV" N
        "[RV]" N "HKR,,NTMPDriver,,hda.sys" N
        "[T]" N "CopyFiles=@WdfCoInstaller01011.dll" N "CopyFiles=Extras" N "CopyFiles=Files" N "AddReg=RT" N
        "[RT]" N "HKR,,NTMPDriver,,hda.sys" N "[Extras]" N "two.sys" N
        "[U]" N "CopyFiles=@two.sys" N "CopyFiles=Files" N "AddReg=RU" N "[RU]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Y]" N "CopyFiles=Files" N "AddReg=RY" N "[RY]" N "HKR,,DevLoader,1,00" N "HKR,,NTMPDriver,,hda.sys" N
        "[O]" N "CopyFiles=Other" N "AddReg=RO" N "[RO]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Other]" N "hda.sys" N
        "[Z]" N "CopyFiles=Lead" N "AddReg=RZ" N "[RZ]" N "HKR,,NTMPDriver,,hda.sys" N "[Lead]" N "hda.sys" N
        "[P]" N "AlsoInstall=P.Helper" N "AddReg=RP" N "[P.Helper]" N "CopyFiles=Files" N
        "[RP]" N "HKR,,NTMPDriver,,hda.sys" N
        "[S]" N "AlsoInstall=S.Helper" N
        "[S.Services]" N "AddService=Ss,2,Ss.Service" N "[Ss.Service]" N "ServiceBinary=%12%\\hda.sys" N
        "[S.Helper]" N "CopyFiles=Files" N "AddReg=RS" N "[RS]" N "HKR,,NTMPDriver,,hda.sys" N
        "[X]" N "CopyFiles=Files" N "AddReg=RX" N "[RX]" N "HKR,,NTMPDriver,0x00020000,\"hda.sys,sbemul.sys\"" N
        "[A]" N "CopyFiles=Files" N "AddReg=Shared,RA" N
        "[RA]" N "HKR,,NTMPDriver,,hda.sys" N
        "[Native.NT]" N "CopyFiles=Files" N "AddReg=Shared" N
        "[Shared]" N "HKR,Drivers\\wave\\wdmaud.drv,Driver,,wdmaud.drv" N
        "[B]" N "CopyFiles=Files" N "AddReg=RB" N
        "[RB]" N "HKR,,NTMPDriver,0x00010001,hda.sys" N
        "[DestinationDirs]" N "Files=10,.\\system32\\.\\drivers" N "Other=10,other" N "Lead=012" N "[Files]" N "hda.sys" N);
    item(&fs, "/in/hda.sys", b, sizeof(b));
    target(&fs, "w95", "x86");
    CHECK("W9b another spelling of directory 12 is not taken for the drivers folder",
          !strstr(report(&fs), "W9a [Z]") && strstr(report(&fs), "the section is left as written: Z" N));
    CHECK("W9b an image copied outside the loader's folders gets no loader",
          !strstr(report(&fs), "W9a [O]") && strstr(report(&fs), "the section is left as written: O" N));
    CHECK("W9b an NT section chosen for 95 shares an AddReg section",
          strstr(inf(&fs), "HKR,Drivers\\wave\\wdmaud.drv,Driver,,wdmaud.drv" N) &&
          strstr(report(&fs), "written as it stands: Shared"));
    CHECK("W9b binary NTMPDriver data names no image", !strstr(report(&fs), "W9a [B]"));
    CHECK("W9b a copy on a CopyFiles line Windows 95 does not read gets no loader",
          !strstr(report(&fs), "W9a [U]") && strstr(report(&fs), "the section is left as written: U" N));
    CHECK("W9b a copy after a CopyFiles line the converter drops gets the loader",
          strstr(report(&fs), "W9a [V]") != NULL);
    CHECK("W9b the first line the converter keeps is the one Windows 95 reads",
          !strstr(report(&fs), "W9a [T]") && strstr(report(&fs), "the section is left as written: T" N));
    CHECK("W9b binary DevLoader data names no loader",
          strstr(report(&fs), "W9a [Y]") && !strstr(inf(&fs), "HKR,,DevLoader,1,00"));
    CHECK("W9b a .Services image beside an image named only through AlsoInstall gets no registration",
          !strstr(report(&fs), "W9a [S]") && strstr(report(&fs), "the section is left as written: S" N));
    CHECK("W9b an image copied only through AlsoInstall gets no loader",
          !strstr(report(&fs), "W9a [P]") &&
          strstr(report(&fs), "not copied from the package by the install section itself, which Windows 95 needs; "
                 "the section is left as written: P" N));
    CHECK("W9b a shortened expandable NTMPDriver becomes a plain string",
          strstr(inf(&fs), "HKR,,NTMPDriver,0x00000000,hda.sys" N) != NULL);
    clear(&fs);

    /* A chain longer than any fixed bound, ending in a cycle. */
    {
        static char chain[8192];
        size_t at;
        unsigned k;
        at = (size_t)sprintf(chain, "%s",
            "[Version]" N "Signature=\"$CHICAGO$\"" N "Class=MEDIA" N
            "[Manufacturer]" N "V=M" N "[M]" N "HD=HDA,PCI\\VEN_8086&DEV_2668" N "Old=L0,*CTL7FFF" N
            "Deep=Deep,PCI\\VEN_8086&DEV_293E" N
            "[HDA]" N "CopyFiles=Files" N "AddReg=Common,Reg" N
            "[Deep]" N "CopyFiles=Files" N "AlsoInstall=L0" N
            "[DeepReg]" N "HKR,,NTMPDriver,,hda.sys" N
            "[Common]" N "HKR,,AssociatedFilters,,\"wdmaud,redbook\"" N
            "[Reg]" N "HKR,,NTMPDriver,,hda.sys" N
            "[DestinationDirs]" N "Files=10,system32\\drivers" N "[Files]" N "hda.sys" N);
        for (k = 0; k < 40; ++k)
            at += (size_t)sprintf(chain + at, "[L%u]" N "AlsoInstall=L%u" N, k, k + 1);
        sprintf(chain + at, "[L40]" N "AddReg=Common,DeepReg" N "AlsoInstall=L0" N);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", chain);
        item(&fs, "/in/hda.sys", b, sizeof(b));
        target(&fs, "w95", "x86");
        CHECK("W9b a 41-section AlsoInstall chain with a cycle",
              strstr(inf(&fs), "HKR,,AssociatedFilters,,\"wdmaud,redbook\"" N) &&
              strstr(report(&fs), "written as it stands: Common") &&
              strstr(report(&fs), "the section is left as written: Deep"));
        clear(&fs);
    }

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@pc.sys" N "[Install.Services]" N
        "AddService=Pc,2,Pc.Service" N "[Pc.Service]" N "ServiceBinary=%12%\\pc.sys" N);
    image(b, 0, "portcls.sys", portcls, COUNT(portcls), 0);
    item(&fs, "/in/pc.sys", b, sizeof(b));
    target(&fs, "nt4", "x86");
    for (i = 0; i < COUNT(portcls); ++i) {
        char line[96];
        sprintf(line, "I8 WinWDM option: portcls.sys!%s | WinWDM class module" N, portcls[i]);
        CHECK(portcls[i], strstr(report(&fs), line));
    }
    CHECK("NT 4.0 PortCls names WDMHOST serves are not missing",
          !strstr(report(&fs), "I8 missing: portcls.sys!"));
    clear(&fs);

    setup(&fs);
    string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@avs.sys" N "[Install.Services]" N
        "AddService=Ks,2,Ks.Service" N "[Ks.Service]" N "ServiceBinary=%12%\\avs.sys" N);
    image(b, 0, "ks.sys", ks, COUNT(ks), 0);
    item(&fs, "/in/avs.sys", b, sizeof(b));
    target(&fs, "nt351", "x86");
    CHECK("NT 3.51 AVStream names WDMHOST serves are not missing",
          strstr(report(&fs), "I8 WinWDM option: ks.sys!KsAcquireControl | WinWDM class module" N) &&
          !strstr(report(&fs), "I8 missing: ks.sys!"));
    clear(&fs);
}

/* The names WINWDM.386 and WDMHOST.SYS answer where the system has no
 * WMILIB.SYS (design record 0213). */
static void wmilib_names(void)
{
    const char *const wmi[] = {"WmiSystemControl", "WmiCompleteRequest", "WmiFireEvent"};
    const char *const systems[] = {"nt31", "nt35", "nt351", "nt4", "w95"};
    unsigned char b[1536];
    char line[128];
    size_t i, j;
    Fs fs;

    image(b, 0, "wmilib.sys", wmi, COUNT(wmi), 0);
    for (i = 0; i < COUNT(systems); ++i) {
        setup(&fs);
        if (!strcmp(systems[i], "w95")) {
            fs.system = "w95";
            fs.build = 1212;
        }
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        target(&fs, systems[i], "x86");
        for (j = 0; j < COUNT(wmi); ++j) {
            sprintf(line, "I2 WinWDM: wmilib.sys!%s" N, wmi[j]);
            CHECK(line, strstr(report(&fs), line));
        }
        clear(&fs);
    }
}

static void win95_kernel_import_names(void)
{
    const char *const hal[] = {"KeLowerIrql", "KeRaiseIrql"};
    /* The paging names are served on both Windows 95 profiles (record 0187). */
    const char *const kernel[] = {"ZwAllocateVirtualMemory", "ZwFreeVirtualMemory", "ZwCreateEvent",
                                  "MmPageEntireDriver", "MmResetDriverPaging"};
    const char *const systems[] = {"w95", "w95", "nt4", "w98se", "me"};
    unsigned char b[1536];
    char line[128];
    size_t i, j;
    Fs fs;

    image(b, 0, "hal.dll", hal, COUNT(hal), 0);
    module_imports(b, 0, "ntoskrnl.exe", kernel, COUNT(kernel));
    for (i = 0; i < COUNT(systems); ++i) {
        int windows95 = i < 2;
        setup(&fs);
        if (windows95) {
            fs.system = "w95";
            fs.build = i == 0 ? 950 : 1212;
        }
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        target(&fs, systems[i], "x86");
        if (windows95) {
            CHECK("I2 checks the requested Windows 95 profile",
                  strstr(report(&fs), i == 0 ? "I2 Windows 95 catalog profile: retail" :
                                               "I2 Windows 95 catalog profile: OSR2") &&
                  !strstr(report(&fs), "I8 missing:"));
        }
        for (j = 0; j < COUNT(kernel); ++j) {
            sprintf(line, "I2 %s: ntoskrnl.exe!%s" N, windows95 ? "WinWDM" : "native", kernel[j]);
            CHECK(line, strstr(report(&fs), line));
        }
        for (j = 0; j < COUNT(hal); ++j) {
            /* The synthetic image imports only kernel and HAL names. */
            sprintf(line, "%s: hal.dll!%s" N,
                    windows95 ? "I2 WinWDM" : i == 2 ? "I2 native" : "I8 missing", hal[j]);
            CHECK(line, strstr(report(&fs), line));
        }
        clear(&fs);
    }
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

/* The default output folder: an 8.3 name for Windows 95, never an existing
 * one; other systems keep <folder>-<os>-<arch>. */
static void default_names(void)
{
    Fs fs;
    const char *w95[] = {"infconvc", "/DriverFolder", "/os", "w95"};
    const char *me[] = {"infconvc", "/DriverFolder", "/os", "me"};
    const char *chosen[] = {"infconvc", "/DriverFolder", "/os", "w95", "/out", "/Chosen-folder"};
    const char *brief[] = {"infconvc", "/DriverFolder", "/os", "w95", "/out", "/WDMHDA~1"};
    char name[64];
    setup(&fs);
    item(&fs, "/DriverFolder", NULL, 0);
    string_file(&fs, "/DriverFolder/dev.inf", BASIC);
    CHECK("P8 Windows 95 default is 8.3", run(&fs, NULL, NULL, COUNT(w95), w95) == 0 &&
          find(&fs, "/INF95/dev.inf") && !strstr(text(&fs, "/INF95/INFCONV.TXT"), "long name") &&
          !strstr(fs.console, "long name"));
    CHECK("P8 Windows 95 default never reuses a folder",
          run(&fs, NULL, NULL, COUNT(w95), w95) == 0 && find(&fs, "/INF95-2/dev.inf"));
    CHECK("P8 Me keeps the long default", run(&fs, NULL, NULL, COUNT(me), me) == 0 &&
          find(&fs, "/DriverFolder-me-x86/dev.inf") &&
          !strstr(text(&fs, "/DriverFolder-me-x86/INFCONV.TXT"), "long name"));
    CHECK("W23 chosen long folder stays and is noted",
          run(&fs, NULL, NULL, COUNT(chosen), chosen) == 0 &&
          strstr(text(&fs, "/Chosen-folder/INFCONV.TXT"), "has a long name") &&
          strstr(fs.console, "has a long name"));
    fs.console[0] = 0;
    CHECK("W23 short alias is not noted", run(&fs, NULL, NULL, COUNT(brief), brief) == 0 &&
          !strstr(text(&fs, "/WDMHDA~1/INFCONV.TXT"), "long name"));
    clear(&fs);
    CHECK("P8 out name in the parent",
          InfConvOutName(name, sizeof(name), "C:\\a\\Long folder", "w95", 0, 99) &&
          !strcmp(name, "C:\\a\\INF95-99"));
    CHECK("P8 out name ends at INF95-99",
          !InfConvOutName(name, sizeof(name), "C:\\a", "w95", 0, 100));
    CHECK("P8 out name of another system",
          InfConvOutName(name, sizeof(name), "C:\\a", "xp", 1, 2) &&
          !strcmp(name, "C:\\a-xp-x64-2"));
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
    default_names();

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

/* The same with the two lists behind one string: HOSTCTL's form, written
 * out where a list has a new name. */
static void names_9x_string(void)
{
    char text[2048], line[128], *at, *end;
    const char *b, *open;
    Fs fs;
    strcpy(text, LONG_9X "[Strings]" N "Lists = \"First.reg,Very_long_maker_registry_section_name.reg\"" N);
    at = strstr(text, "AddReg = First.reg," N);
    end = strstr(text, "CopyFiles = @wdm.sys");
    memmove(at + 18, end, strlen(end) + 1);
    memcpy(at, "AddReg = %Lists%" N, 18);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", text);
    item(&fs, "/in/wdm.sys", "image", 5);
    target(&fs, "w98se", "x86");
    b = strstr(inf(&fs), "HKR,,B,,2");
    for (open = b; open && open > inf(&fs) && *open != '['; --open)
        ;
    line[0] = 0;
    if (b)
        sprintf(line, "First.reg,%.*s", (int)strcspn(open + 1, "]"), open + 1);
    CHECK("a long name in a string of lists follows its section", b && !strstr(line, "Very_long") && strstr(inf(&fs), line));
    clear(&fs);
}

static void names_9x(void)
{
    static const char *const systems[] = {"w98se", "me"};
    char first[16384], short_ref[64];
    const char *install, *p;
    size_t i, longest;
    Fs fs;
    names_9x_string();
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
           strstr(text(&fs, "/out/wl.inf"), "HKR,,DevLoader,,*ntkern" N) &&
           strstr(text(&fs, "/out/wl.inf"), "HKR,,NTMPDriver,,wl.sys" N));
    clear(&fs);
    free(input);
}

#define NET_MODELS "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N \
    "[Manufacturer]" N "Vendor=Models,NTx86.6.0" N "[Models.NTx86.6.0]" N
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
        CHECK("W7 stages the image with missing imports", find(&fs, "/out/rtwlanu.sys"));
        CHECK("W9 uses the WDM loader", strstr(inf(&fs), "HKR,,NTMPDriver,,rtwlanu.sys" N));
        written = inf(&fs);
        CHECK("W7 drops the Virtual Wi-Fi Include and Needs",
              *written && !strstr(written, "netvwifibus.inf") && !strstr(written, "VWiFiBus."));
        CHECK("W7 reports the dropped system INF sections",
              strstr(report(&fs), "system INF sections on target"));
        clear(&fs);
    }
}

static void pci_aspm_fixture(Fs *fs, const char *include, const char *needs)
{
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    static const char format[] =
        "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N
        "[Manufacturer]" N "Vendor=Models,NTx86" N
        "[Models.NTx86]" N "Wireless Adapter=X.ndi,PCI\\VEN_FFFF&DEV_0001" N
        "[X.ndi.NTX86]" N "Characteristics=0x84" N "BusType=5" N
        "AddReg=RadioReg" N "CopyFiles=RadioFiles" N
        "*IfType=71" N "*MediaType=16" N "*PhysicalMediaType=9" N
        "Include = %s" N "%s"
        "[X.ndi.NTX86.Services]" N "AddService=Radio,2,RadioService,RadioEventLog" N
        "[RadioService]" N "ServiceType=1" N "StartType=3" N "ErrorControl=1" N
        "ServiceBinary=%%12%%\\radio.sys" N
        "[RadioEventLog]" N "AddReg=EventReg" N
        "[EventReg]" N "HKR,,EventMessageFile,0x00020000,\"%%12%%\\radio.sys\"" N
        "[RadioReg]" N "HKR,Ndi\\Interfaces,LowerRange,0,ethernet" N
        "[RadioFiles]" N "radio.sys" N "[DestinationDirs]" N "RadioFiles=12" N;
    unsigned char binary[1536];
    char input[sizeof(format) + sizeof("machine.inf,netvwifibus.inf") +
               sizeof("Needs = PciASPMOptOut,,VWiFiBus.CopyFiles" N
                      "[PciASPMOptIn]" N "AddReg=ASPM.Reg" N
                      "[ASPM.Reg]" N "HKR,,LocalASPM,0,yes" N)];
    int length;

    length = snprintf(input, sizeof(input), format, include, needs);
    if (length < 0 || (size_t)length >= sizeof(input))
        abort();
    setup(fs);
    string_file(fs, "/in/dev.inf", input);
    image(binary, 0, "ndis.sys", modern, COUNT(modern), 0);
    item(fs, "/in/radio.sys", binary, sizeof(binary));
}

static void pci_aspm_opt_in(void)
{
    enum { FIRST_NT = 3, VISTA_TARGET = 6 };
    enum { UNKNOWN = 1, BOTH_ASPM, MIXED };
    static const struct {
        const char *name;
        int success_rc;
    } systems[] = {
        {"w98se", 1}, {"me", 1}, {"w95", 1}, {"xp", 1},
        {"w2k", 1}, {"nt4", 1}, {"vista", 1}, {"w7", 1}
    };
    static const char *const needs[] = {
        "Needs = PciASPMOptIn" N,
        "Needs = SomeUnknownSection" N,
        "Needs = PciASPMOptIn,PciASPMOptOut" N,
        "Needs = PciASPMOptIn,SomeUnknownSection" N
    };
    const char *written, *notes, *install;
    size_t i, j;
    int rc;
    Fs fs;

    for (i = 0; i < COUNT(systems); ++i) {
        for (j = 0; j < COUNT(needs); ++j) {
            int before_vista = i < VISTA_TARGET;
            int unknown = j == UNKNOWN || j == MIXED || j == BOTH_ASPM;

            pci_aspm_fixture(&fs, "machine.inf", needs[j]);
            rc = target(&fs, systems[i].name, "x86");
            written = inf(&fs);
            notes = report(&fs);
            install = section_of(written, i < FIRST_NT ? "X.ndi" : "X.ndi.NTX86");
            CHECK("W7 writes the converted ASPM fixture and service image",
                  rc == systems[i].success_rc && *written && find(&fs, "/out/radio.sys"));
            if (i < FIRST_NT)
                CHECK("W9 uses the WDM loader", strstr(written, "HKR,,NTMPDriver,,radio.sys" N));
            CHECK("W7 reports SomeUnknownSection as unknown when present",
                  !!strstr(notes, "W7 Needs not known on target: SomeUnknownSection" N) == (j == UNKNOWN || j == MIXED));
            CHECK("W7 uses the legacy opt-out path for the mixed ASPM list",
                  !!strstr(notes, "W7 Needs not known on target: PciASPMOptIn" N) ==
                  (j == BOTH_ASPM) &&
                  !strstr(notes, "W7 Needs not known on target: PciASPMOptOut" N));
            if (before_vista && j != UNKNOWN && j != BOTH_ASPM)
                CHECK("W7 drops ASPM Needs before Vista",
                      !strstr(written, "PciASPMOptIn") && !strstr(written, "PciASPMOptOut"));
            if (before_vista && !unknown) {
                CHECK("W7 drops and reports machine.inf when only ASPM Needs are removed",
                      *install && !strstr(install, "Include") && !strstr(install, "Needs") &&
                      !strstr(written, "Include = machine.inf" N) &&
                      strstr(notes, "Include = machine.inf -> dropped"));
                CHECK("W7 reports dropped ASPM Needs",
                      strstr(notes, "Needs = PciASPMOptIn -> dropped | system INF sections on target"));
            } else {
                CHECK("W7 keeps machine.inf and the expected Needs in the install section",
                      strstr(install, "Include = machine.inf" N) &&
                      strstr(install, before_vista && j == BOTH_ASPM ? needs[0] :
                                      needs[before_vista ? UNKNOWN : j]));
            }
            if (before_vista && j == MIXED)
                CHECK("W7 reports removing ASPM opt-in from mixed Needs before Vista",
                      strstr(notes, "Needs = PciASPMOptIn,SomeUnknownSection -> "
                                    "Needs = SomeUnknownSection | system INF sections on target" N));
            CHECK("W7 reports unverified ASPM opt-in availability on Vista only",
                  !!strstr(notes, "W7 Vista availability unverified: PciASPMOptIn" N) ==
                  (i == VISTA_TARGET && (j == 0 || j == MIXED)));
            CHECK("W7 reports unverified ASPM opt-out availability for both names on Vista only",
                  !!strstr(notes, "W7 Vista availability unverified: PciASPMOptOut" N) ==
                  (i == VISTA_TARGET && j == BOTH_ASPM));
            clear(&fs);
        }
    }
}

static void pci_aspm_local(void)
{
    static const char *const targets[] = {"w98se", "me", "w95", "xp", "vista", "w7"};
    static const char *const names[] = {"PciASPMOptIn", "PciASPMOptOut"};
    char needs[128], line[64];
    const char *install;
    size_t i, j;
    int unknown, rc;
    Fs fs;

    for (i = 0; i < COUNT(targets); ++i) {
        for (j = 0; j < COUNT(names); ++j) {
            for (unknown = 0; unknown <= 1; ++unknown) {
                sprintf(line, "Needs = %s%s" N, names[j], unknown ? ",SomeUnknownSection" : "");
                sprintf(needs, "%s[%s]" N "AddReg=ASPM.Reg" N
                        "[ASPM.Reg]" N "HKR,,LocalASPM,0,yes" N, line, names[j]);
                pci_aspm_fixture(&fs, "machine.inf", needs);
                rc = target(&fs, targets[i], "x86");
                install = section_of(inf(&fs), i < 3 ? "X.ndi" : "X.ndi.NTX86");
                CHECK("v1.4 keeps the Include for a local opt-in, an unknown Need, or Vista and later",
                      !!strstr(install, "Include = machine.inf" N) == (j == 0 || unknown || i >= 4));
                CHECK("The v1.4 install reaches the local ASPM registry data when its Need is kept",
                      rc != 2 &&
                      !!strstr(install, line) == (j == 0 || i >= 4) &&
                      !!strstr(section_of(inf(&fs), names[j]), "AddReg=ASPM.Reg" N) ==
                      (j == 0 || i >= 4) &&
                      !!strstr(section_of(inf(&fs), "ASPM.Reg"), "HKR,,LocalASPM,0,yes" N) ==
                      (j == 0 || i >= 4));
                clear(&fs);
            }
        }
    }
}

static void source_disks_and_copy_flags_9x(void)
{
    static const char *const systems[] = {"w95", "w98", "w98se", "me", "w2k", "xp"};
    static const struct {
        const char *input, *output;
    } disks[] = {
        {"1 = %DiskDescription%", "1 = %DiskDescription%,,,"},
        {"2 = Disk,", "2 = Disk,,,"},
        {"3 = Disk,tag,", "3 = Disk,tag,,"},
        {"4 = Disk,,,", "4 = Disk,,,"},
        {"5 = Disk,,,,0x10", "5 = Disk,,,,0x10"},
        {"6 = \"Disk, \"\"quoted\"\"\", tag", "6 = \"Disk, \"\"quoted\"\"\", tag,,"},
        {"7 =", "7 = ,,,"}
    }, files[] = {
        {"RTNICPRO.DLL,,,0x00006000", "RTNICPRO.DLL,,,0x0"},
        {"a.dat,,,0x1000", "a.dat,,,0x0"},
        {"b.dat,,,0x2002", "b.dat,,,0x2"},
        {"c.dat,,,8194", "c.dat,,,2"},
        {"d.dat,,,flags", "d.dat,,,flags"},
        {"e.dat,,,0x00000002", "e.dat,,,0x00000002"},
        {"f.dat,,,0x100004abc", "f.dat,,,0xabc"},
        {"g.dat,,,0x6000junk", "g.dat,,,0x6000junk"}
    };
    const char *const decorated = "8 = Decorated";
    const char *const deleted = "old.dat,,,0x1000";
    const char *const renamed = "new.dat,old.dat,,8194";
    char input[2048], row[128];
    const char *rows;
    size_t i, j;
    int nt;
    Fs fs;

    strcpy(input, BASIC "CopyFiles=RTLDLL.CopyFiles" N "DelFiles=Old" N "RenFiles=New" N
           "[RTLDLL.CopyFiles]" N);
    for (j = 0; j < COUNT(files); ++j) {
        strcat(input, files[j].input);
        strcat(input, N);
    }
    strcat(input, "[Old]" N);
    strcat(input, deleted);
    strcat(input, N "[New]" N);
    strcat(input, renamed);
    strcat(input, N "[SourceDisksNames]" N);
    for (j = 0; j < COUNT(disks); ++j) {
        strcat(input, disks[j].input);
        strcat(input, N);
    }
    strcat(input, "[SourceDisksNames.x86]" N);
    strcat(input, decorated);
    strcat(input, N "[Strings]" N "DiskDescription=Disk" N);

    for (i = 0; i < COUNT(systems); ++i) {
        nt = i >= 4;
        setup(&fs);
        string_file(&fs, "/in/dev.inf", input);
        CHECK(systems[i], target(&fs, systems[i], "x86") != 2);
        rows = section_of(inf(&fs), "SourceDisksNames");
        for (j = 0; j < COUNT(disks); ++j) {
            sprintf(row, "%s" N, nt ? disks[j].input : disks[j].output);
            CHECK("W26 source disk fields", strstr(rows, row));
        }
        sprintf(row, "%s%s" N, decorated, nt ? "" : ",,,");
        CHECK("W26 decorated source disk section", strstr(section_of(inf(&fs), "SourceDisksNames.x86"), row));
        CHECK("W26 only padded rows reported", occurrences(report(&fs), "W26 [") == (nt ? 0 : 6));
        if (!nt)
            CHECK("W26 report text", strstr(report(&fs),
                  "W26 [SourceDisksNames] 1 = %DiskDescription% -> 1 = %DiskDescription%,,,"
                  " | the form the 9x setup engine installs from" N));

        rows = section_of(inf(&fs), "RTLDLL.CopyFiles");
        for (j = 0; j < COUNT(files); ++j) {
            sprintf(row, "%s" N, nt ? files[j].input : files[j].output);
            CHECK("W27 copy flags", strstr(rows, row));
        }
        CHECK("W27 delete list untouched", strstr(section_of(inf(&fs), "Old"), deleted));
        CHECK("W27 rename list untouched", strstr(section_of(inf(&fs), "New"), renamed));
        CHECK("W27 only changed flags reported", occurrences(report(&fs), "W27 [") == (nt ? 0 : 5));
        if (!nt)
            CHECK("W27 report text", strstr(report(&fs),
                  "W27 [RTLDLL.CopyFiles] RTNICPRO.DLL,,,0x00006000 -> RTNICPRO.DLL,,,0x0 | NT copy flags" N));
        clear(&fs);
    }
}

/* Task 7.17: the catalog leaves a 9x INF in every form a vendor writes it,
 * with its own source disk entry left harmless; DelReg is no part of it. */
static void catalog_9x(void)
{
    static const char *const systems[] = {"w95", "w98", "w98se", "me", "nt4", "w2k", "xp", "ws03"};
    static const char *const forms[] = {
        "CatalogFile=longcatalog.cat" N,
        "catalogfile = \"longcatalog.cat\" ; signed" N,
        "CatalogFile=%Cat%" N,
        "CatalogFile.NT=longcatalog.cat" N,
        "CatalogFile.NTx86=longcatalog.cat" N "CatalogFile=other.cat" N
    };
    char text[2048];
    const char *converted;
    size_t i, k;
    Fs fs;

    for (i = 0; i < COUNT(systems); ++i)
        for (k = 0; k < COUNT(forms); ++k) {
            int nine = i < 4;
            setup(&fs);
            sprintf(text, "[Version]" N "Signature=\"$Windows NT$\"" N "Class=System" N "%s"
                    "[Manufacturer]" N "V=M" N "[M]" N "Desc=I,PCI\\VEN_0001" N
                    "[I]" N "CopyFiles=Files" N "DelReg=Old" N "AddReg=New" N
                    "[I.NT]" N "CopyFiles=Files" N "DelReg=Old" N "AddReg=New" N
                    "[I.NT.Services]" N "AddService=Svc,2,Service" N
                    "[Service]" N "ServiceBinary=%%12%%\\good.sys" N
                    "[Files]" N "good.sys" N "[Old]" N "HKR,,Gone" N "[New]" N "HKR,,Here,,1" N
                    "[DestinationDirs]" N "DefaultDestDir=12" N
                    "[SourceDisksNames]" N "1=\"Disk\",,," N
                    "[SourceDisksFiles]" N "good.sys=1" N "longcatalog.cat=1" N
                    "[Strings]" N "Cat=\"longcatalog.cat\"" N, forms[k]);
            string_file(&fs, "/in/dev.inf", text);
            string_file(&fs, "/in/longcatalog.cat", "catalog");
            string_file(&fs, "/in/other.cat", "other");
            string_file(&fs, "/in/good.sys", "driver");
            CHECK(systems[i], target(&fs, systems[i], "x86") != 2);
            converted = inf(&fs);
            if (nine) {
                CHECK("7.17 no catalog line in any form on 9x",
                      !strstr(converted, "CatalogFile") && !strstr(converted, "catalogfile"));
                CHECK("7.17 no catalog file and no 8.3 name for it on 9x",
                      !find(&fs, "/out/longcatalog.cat") && !find(&fs, "/out/other.cat") &&
                      !find(&fs, "/out/LONGCATA.CAT") && !strstr(report(&fs), "longcatalog.cat ->"));
            } else {
                CHECK("7.17 the applicable catalog line kept on NT",
                      strstr(converted, "atalogFile") || strstr(converted, "catalogfile"));
                CHECK("7.17 the applicable catalog copied on NT",
                      find(&fs, "/out/longcatalog.cat") && !find(&fs, "/out/other.cat"));
            }
            CHECK("7.17 the copy list and DelReg are kept",
                  strstr(section_of(converted, "Files"), "good.sys" N) &&
                  strstr(converted, "DelReg") && strstr(section_of(converted, "Old"), "HKR,,Gone" N));
            clear(&fs);
        }
}

/* W23: the 9x setup engine opens sources by 8.3 names only. The shape of
 * the Windows 7 RTL8157 package that Setup could not finish on 98 SE and Me
 * (rtump62x86.cat, rtump62x86.sys, RtNicProp32.dll). */
static void names_83_9x(void)
{
    static const char *const systems[] = {"w98se", "me", "w95", "w98", "w2k", "xp"};
    static const char *const modern[] = {"NdisMRegisterMiniportDriver"};
    unsigned char b[1536];
    const char *converted, *copy;
    size_t i;
    Fs fs;

    image(b, 0, "ndis.sys", modern, COUNT(modern), 0);
    for (i = 0; i < COUNT(systems); ++i) {
        int nine = i < 4;
        setup(&fs);
        string_file(&fs, "/in/dev.inf", "[Version]" N "Signature=\"$Windows NT$\"" N "Class=Net" N
                    "CatalogFile=rtump62x86.cat" N "CatalogFile.NTamd64=RTNICPRO.DLL" N
                    "[Manufacturer]" N "Vendor=Models,NTx86.6.0" N "[Models.NTx86.6.0]" N
                    "Device=Install,USB\\VID_0BDA&PID_8157" N
                    "[Install.NT]" N "CopyFiles=Files,Prop" N
                    "[Install.NT.Services]" N "AddService=rtump62x86,2,Service" N
                    "[Service]" N "ServiceBinary=%12%\\rtump62x86.sys" N
                    "[Files]" N "rtump62x86.sys" N
                    "[Prop]" N "RtNicProp32.dll,,,0x2002" N "longnam1.dll" N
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
            CHECK("W18 catalog dropped and reported", !strstr(converted, "CatalogFile") &&
                  occurrences(report(&fs), "W18 catalog dropped: the 9x setup engine asks for it and checks no signature" N) == 2);
            CHECK("W23 only copy lists and sources get 8.3 names",
                  strstr(copy, "RTUMP62X.SYS" N) &&
                  strstr(section_of(converted, "Prop"), "RTNICPRO.DLL,,,0x2" N) &&
                  strstr(section_of(converted, "Prop"), "longnam1.dll" N) &&
                  strstr(section_of(converted, "SourceDisksFiles"), "RTUMP62X.SYS = 1" N) &&
                  strstr(section_of(converted, "SourceDisksFiles"), "RTNICPRO.DLL = 1" N) &&
                  !strstr(converted, "rtump62x86.") && !strstr(converted, "RtNicProp32"));
            if (i == 0)
                CHECK("W27 masks copy flags after the 8.3 rename on 98 SE",
                      strstr(report(&fs), "W27 [Prop] RTNICPRO.DLL,,,0x2002 -> RTNICPRO.DLL,,,0x2"
                             " | NT copy flags" N));
            CHECK("W23 the files written under their 8.3 names",
                  !find(&fs, "/out/RTUMP62X.CAT") && find(&fs, "/out/drv/RTUMP62X.SYS") &&
                  find(&fs, "/out/drv/RTNICPRO.DLL") && find(&fs, "/out/drv/longnam1.dll") &&
                  !memcmp(find(&fs, "/out/drv/RTUMP62X.SYS")->data, b, sizeof(b)) &&
                  !find(&fs, "/out/rtump62x86.cat") && !find(&fs, "/out/drv/rtump62x86.sys") &&
                  !find(&fs, "/out/drv/RtNicProp32.dll"));
            CHECK("W23 reported, the renamed files not reported as skipped",
                  strstr(report(&fs), "W23 8.3 name for the 9x setup engine: rtump62x86.sys -> RTUMP62X.SYS") &&
                  strstr(report(&fs), "W23 8.3 name for the 9x setup engine: RtNicProp32.dll -> RTNICPRO.DLL") &&
                  !strstr(report(&fs), "rtump62x86.cat ->") &&
                  occurrences(report(&fs), "P6 skipped: ") == 1 &&
                  strstr(report(&fs), "P6 skipped: rtump62x86.cat" N));
            CHECK("W23 the 9x loader values name the 8.3 image",
                  strstr(converted, "HKR,,NTMPDriver,,RTUMP62X.SYS" N));
        } else {
            CHECK("W23 NT targets keep the long names",
                  strstr(converted, "rtump62x86.sys") && strstr(converted, "RtNicProp32.dll") &&
                  find(&fs, "/out/drv/rtump62x86.sys") && !strstr(report(&fs), "W23"));
            CHECK("W18 NT keeps the applicable catalog",
                  strstr(converted, "CatalogFile=rtump62x86.cat" N) &&
                  !strstr(converted, "CatalogFile.NTamd64") &&
                  find(&fs, "/out/rtump62x86.cat") && strstr(report(&fs), "catalog no longer matches"));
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
          strstr(converted, "HKR,,NTMPDriver,,LONGNAM1.SYS" N));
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
static const char aspm_package_original[] =
    "Include=netvwifibus.inf,ks.inf\nNeeds=VWiFiBus.CopyFiles,KS.Registration";

static const char aspm_inf[] =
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

static void aspm_fixture(Fs *fs, const char *directives, const char *import)
{
    unsigned char binary[1536];
    const char *names[] = {import};
    char input[sizeof(aspm_inf) + 512];
    setup(fs);
    strcpy(input, aspm_inf);
    CHECK("ASPM fixture has an Include and Needs to replace",
          replace_once(input, sizeof(input), aspm_package_original, directives));
    string_file(fs, "/in/dev.inf", input);
    string_file(fs, "/in/vendor.cat", "catalog");
    string_file(fs, "/in/disk/WdfCoInstaller01009.dll", "coinstaller");
    image(binary, 0, "ndis.sys", names, COUNT(names), 0);
    item(fs, "/in/disk/drivers/vendor.sys", binary, sizeof(binary));
}

static void pci_aspm_paths(void)
{
    static const struct {
        const char *file;
        const char *need;
        int opt_in;
    } spellings[] = {
        {"machine.inf", "PciASPMOptIn", 1},
        {"machine.inf", "PciASPMOptOut", 0},
        {"MACHINE.INF", "PCIASPMOPTIN", 1},
        {"Machine.Inf", "pciaspmoptout", 0}
    };
    static const struct {
        const char *name;
        int success_rc;
        int drops_aspm;
    } nt_targets[] = {
        {"xp", 1, 1}, {"w2k", 1, 1}, {"nt4", 1, 1}, {"vista", 1, 0}, {"w7", 1, 0}
    };
    static const char *const targets_9x[] = {"w98se", "me", "w95"};
    char needs[32], unknown[80], include_line[32];
    const char *file, *need, *install;
    size_t i, j;
    int rc;
    Fs fs;

    for (i = 0; i < COUNT(spellings); ++i) {
        file = spellings[i].file;
        need = spellings[i].need;
        sprintf(needs, "Needs = %s" N, need);
        sprintf(unknown, "W7 Needs not known on target: %s" N, need);
        sprintf(include_line, "Include = %s" N, file);
        for (j = 0; j < COUNT(nt_targets); ++j) {
            pci_aspm_fixture(&fs, file, needs);
            rc = target(&fs, nt_targets[j].name, "x86");
            install = section_of(inf(&fs), "X.ndi.NTX86");
            CHECK(nt_targets[j].name,
                  rc == nt_targets[j].success_rc && *install && !strstr(report(&fs), unknown));
            if (nt_targets[j].drops_aspm)
                CHECK("W7 drops the ASPM Include and Needs before Vista",
                      !strstr(install, "Include") && !strstr(install, "Needs") &&
                      !strstr(inf(&fs), file) && !strstr(inf(&fs), need));
            else
                CHECK("W7 Vista/Windows 7 keep the ASPM Include and Needs in the install section",
                      strstr(install, include_line) && strstr(install, needs));
            clear(&fs);

            pci_aspm_fixture(&fs, "ks.inf", needs);
            rc = target(&fs, nt_targets[j].name, "x86");
            install = section_of(inf(&fs), "X.ndi.NTX86");
            CHECK("W7 keeps ks.inf and the unknown ASPM Needs in the install section",
                  rc == nt_targets[j].success_rc && strstr(install, "Include = ks.inf" N) &&
                  strstr(install, needs) && strstr(report(&fs), unknown));
            clear(&fs);
        }
        for (j = 0; j < COUNT(targets_9x); ++j) {
            pci_aspm_fixture(&fs, "ks.inf", needs);
            CHECK("9x keeps ks.inf and the unknown ASPM Needs with the WDM loader",
                  target(&fs, targets_9x[j], "x86") == 1 &&
                  strstr(inf(&fs), "HKR,,NTMPDriver,,radio.sys" N) &&
                  strstr(section_of(inf(&fs), "X.ndi"), "Include = ks.inf" N) &&
                  strstr(section_of(inf(&fs), "X.ndi"), needs) &&
                  strstr(report(&fs), unknown));
            clear(&fs);
        }
    }
}

static void aspm_package_sibling(Fs *fs, const char *path, const char *directives)
{
    char sibling[sizeof(aspm_inf) + 128];
    Item *vendor = find(fs, "/in/disk/drivers/vendor.sys");
    strcpy(sibling, aspm_inf);
    CHECK("The package sibling has its own model and image",
          replace_once(sibling, sizeof(sibling), "\\vendor.sys", "\\other.sys") &&
          replace_once(sibling, sizeof(sibling), "vendor.sys,,,2", "other.sys,,,2") &&
          replace_once(sibling, sizeof(sibling), "vendor.sys=1,drivers", "other.sys=1,drivers") &&
          replace_once(sibling, sizeof(sibling), "XP Device=Install,PCI\\VEN_1234",
                       "Other Device=Install,PCI\\VEN_5678") &&
          replace_once(sibling, sizeof(sibling), aspm_package_original, directives));
    item(fs, "/in/disk/drivers/other.sys", vendor->data, vendor->size);
    string_file(fs, path, sibling);
}

static void pci_aspm_package(void)
{
    static const char *const device[] = {"/device:PCI\\VEN_1234"};
    static const char aspm_section[] =
        "[PciASPMOptIn]\nAddReg=ASPM.Reg\n[ASPM.Reg]\nHKR,,PackageASPM,0,yes";
    char directives[sizeof("Needs=PciASPMOptIn\n") + sizeof(aspm_section)];
    const char *install, *machine;
    Fs fs;
    int mode, rc;

    for (mode = 0; mode < 3; ++mode) {
        aspm_fixture(&fs, "Include=MaChInE.InF\nNeeds=PciASPMOptIn", "NdisMRegisterMiniportDriver");
        if (mode) {
            sprintf(directives, "Needs=PciASPMOptIn\n%s", aspm_section);
            aspm_package_sibling(&fs, "/in/machine.inf", directives);
        }
        if (mode == 2)
            rc = choose_run(&fs, "xp", device, COUNT(device));
        else
            rc = target(&fs, "xp", "x86");
        install = section_of(inf(&fs), "Install.NT");
        machine = text(&fs, "/out/machine.inf");
        if (!mode) {
            CHECK("XP drops the inbox machine.inf Include and ASPM Needs",
                  rc != 2 && *install && !strstr(install, "Include") &&
                  !strstr(install, "Needs") && !find(&fs, "/out/machine.inf"));
        } else {
            CHECK("Ordinary XP keeps the package Include and warns on the external Needs",
                  rc == 1 && strstr(install, "Include=MaChInE.InF" N) &&
                  strstr(install, "Needs=PciASPMOptIn" N) &&
                  occurrences(report(&fs), "W7 Needs not known on target: PciASPMOptIn" N) == 1);
            if (mode == 1)
                CHECK("Whole XP conversion keeps the sibling's own reachable ASPM data",
                      strstr(section_of(machine, "PciASPMOptIn"), "AddReg=ASPM.Reg" N) &&
                      strstr(section_of(machine, "ASPM.Reg"), "HKR,,PackageASPM,0,yes" N));
            else
                CHECK("Device selection omits the unrelated sibling as in v1.4",
                      !*machine && !strstr(report(&fs), "S9 converted whole"));
        }
        clear(&fs);
    }

    {
        aspm_fixture(&fs, "Include=MaChInE.InF\nNeeds=PciASPMOptIn", "NdisMRegisterMiniportDriver");
        aspm_package_sibling(&fs, "/in/machine.inf", aspm_section);
        rc = target(&fs, "xp", "x86");
        install = section_of(inf(&fs), "Install.NT");
        machine = text(&fs, "/out/machine.inf");
        CHECK("Ordinary XP retains the Include and unverified package-only Needs",
              rc == 1 && strstr(install, "Include=MaChInE.InF" N) &&
              strstr(install, "Needs=PciASPMOptIn" N) &&
              strstr(report(&fs), "W7 Needs not known on target: PciASPMOptIn" N));
        CHECK("Ordinary XP keeps the unrelated model and omits its unreferenced ASPM section",
              strstr(machine, "Other Device") && !strstr(machine, "[PciASPMOptIn]" N) &&
              !strstr(machine, "[ASPM.Reg]" N));
        clear(&fs);
    }
}

static void pci_aspm_opt_out_virtual_wifi(void)
{
    static const char *const includes[] = {
        "machine.inf,netvwifibus.inf", "netvwifibus.inf,machine.inf"
    };
    static const struct {
        const char *input;
        const char *xp_needs;
    } needs[] = {
        {"Needs=PciASPMOptOut,VWiFiBus.CopyFiles", "Needs = VWiFiBus.CopyFiles"},
        {"Needs=VWiFiBus.CopyFiles,pciaspmoptout", "Needs = VWiFiBus.CopyFiles"},
        {"Needs=PciASPMOptOut,,VWiFiBus.CopyFiles", "Needs = ,VWiFiBus.CopyFiles"},
        {"Needs=PciASPMOptOut,", "Needs = "}
    };
    static const char *const targets_9x[] = {"w95", "w98se", "me"};
    static const char reason[] = "system INF sections on target";
    char input[128], expected[192];
    const char *install, *notes;
    Fs fs;
    size_t i, j, k;
    int rc;

    for (i = 0; i < COUNT(includes); ++i) {
        for (j = 0; j < COUNT(needs); ++j) {
            sprintf(input, "%s" N, needs[j].input);
            for (k = 0; k < COUNT(targets_9x); ++k) {
                pci_aspm_fixture(&fs, includes[i], input);
                rc = target(&fs, targets_9x[k], "x86");
                CHECK(targets_9x[k], rc == 1 &&
                      strstr(inf(&fs), "HKR,,NTMPDriver,,radio.sys" N) &&
                      !strstr(section_of(inf(&fs), "X.ndi"), "VWiFiBus.CopyFiles"));
                clear(&fs);
            }

            pci_aspm_fixture(&fs, includes[i], input);
            rc = target(&fs, "xp", "x86");
            install = section_of(inf(&fs), "X.ndi.NTX86");
            notes = report(&fs);
            sprintf(expected, "Include = %s" N, includes[i]);
            CHECK("XP keeps both Includes for the mixed ASPM opt-out", rc == 1 &&
                  strstr(install, expected) && !strstr(notes, "W7 [X.ndi.NTX86] Include"));
            sprintf(expected, "%s" N, needs[j].xp_needs);
            CHECK("XP keeps the Needs remaining after the opt-out is dropped", strstr(install, expected));
            sprintf(expected, "W7 [X.ndi.NTX86] %s -> %s | %s" N,
                    needs[j].input, needs[j].xp_needs, reason);
            CHECK("XP reports the ASPM opt-out rewrite", strstr(notes, expected) &&
                  strstr(notes, "W7 Include not known on target: netvwifibus.inf" N) &&
                  !!strstr(notes, "W7 Needs not known on target: VWiFiBus.CopyFiles" N) ==
                  !!strstr(needs[j].input, "VWiFiBus.CopyFiles"));
            clear(&fs);

        }
    }
}

static void pci_aspm_local_virtual_wifi(void)
{
    static const char *const includes[] = {
        "machine.inf,netvwifibus.inf", "netvwifibus.inf,machine.inf"
    };
    static const struct {
        const char *input;
        const char *xp_needs;
    } needs[] = {
        {"PciASPMOptOut,VWiFiBus.CopyFiles", "VWiFiBus.CopyFiles"},
        {"VWiFiBus.CopyFiles,PciASPMOptOut", "VWiFiBus.CopyFiles"},
        {"PciASPMOptOut,,VWiFiBus.CopyFiles", ",VWiFiBus.CopyFiles"},
        {"VWiFiBus.CopyFiles,,PciASPMOptOut", "VWiFiBus.CopyFiles,"}
    };
    static const char *const targets_9x[] = {"w95", "w98se", "me"};
    static const char local[] =
        "[PciASPMOptOut]" N "AddReg=ASPM.Reg" N
        "[ASPM.Reg]" N "HKR,,LocalASPM,0,yes" N;
    char input[192], expected[80];
    const char *install;
    size_t i, j, k;
    Fs fs;

    for (i = 0; i < COUNT(includes); ++i) {
        for (j = 0; j < COUNT(needs); ++j) {
            sprintf(input, "Needs = %s" N "%s", needs[j].input, local);
            for (k = 0; k < COUNT(targets_9x); ++k) {
                pci_aspm_fixture(&fs, includes[i], input);
                CHECK(targets_9x[k], target(&fs, targets_9x[k], "x86") == 1 &&
                      strstr(inf(&fs), "HKR,,NTMPDriver,,radio.sys" N) &&
                      !strstr(section_of(inf(&fs), "X.ndi"), "VWiFiBus.CopyFiles"));
                clear(&fs);
            }

            pci_aspm_fixture(&fs, includes[i], input);
            CHECK("XP converts the local opt-out and Virtual Wi-Fi pair",
                  target(&fs, "xp", "x86") == 1);
            install = section_of(inf(&fs), "X.ndi.NTX86");
            sprintf(expected, "Include = %s" N, includes[i]);
            CHECK("XP keeps both Includes", strstr(install, expected));
            sprintf(expected, "Needs = %s" N, needs[j].xp_needs);
            CHECK("XP drops the local opt-out Need and its registry data",
                  strstr(install, expected) && !strstr(inf(&fs), "LocalASPM"));
            clear(&fs);

        }
    }
}

static void pci_aspm_opt_out_package(void)
{
    static const char *const targets_9x[] = {"w98se", "w95"};
    static const char *const directives[] = {
        "Include=machine.inf\nNeeds=PciASPMOptOut",
        "Include=machine.inf\nNeeds=PciASPMOptOut\n"
        "[PciASPMOptOut]\nAddReg=LocalASPM.Reg\n[LocalASPM.Reg]\nHKR,,LocalASPM,0,yes"
    };
    static const char sibling[] =
        "[PciASPMOptOut]\nAddReg=ASPM.Reg\n[ASPM.Reg]\nHKR,,PackageASPM,0,yes";
    static const char registration[] = "NdisMRegisterMiniportDriver";
    const char *install;
    size_t i, j;
    Fs fs;

    for (i = 0; i < COUNT(directives); ++i) {
        aspm_fixture(&fs, directives[i], registration);
        aspm_package_sibling(&fs, "/in/machine.inf", sibling);
        CHECK("Ordinary XP converts with a package machine.inf and an opt-out Needs",
              target(&fs, "xp", "x86") == 1 && find(&fs, "/out/machine.inf"));
        install = section_of(inf(&fs), "Install.NT");
        CHECK("Ordinary XP handles an opt-out Needs as before with a package machine.inf: Include dropped",
              !strstr(install, "Include=machine.inf" N) && !strstr(install, "Include = machine.inf" N));
        CHECK("Ordinary XP drops both external and local opt-out Needs",
              !strstr(install, "PciASPMOptOut") &&
              !strstr(inf(&fs), "LocalASPM"));
        CHECK("Ordinary XP reports the dropped Include and Needs",
              strstr(report(&fs), "Include=machine.inf -> dropped | system INF sections on target") &&
              strstr(report(&fs), "Needs=PciASPMOptOut -> dropped | system INF sections on target"));
        clear(&fs);

        for (j = 0; j < COUNT(targets_9x); ++j) {
            aspm_fixture(&fs, directives[i], registration);
            aspm_package_sibling(&fs, "/in/machine.inf", sibling);
            CHECK("9x converts an opt-out Needs with a package machine.inf",
                  target(&fs, targets_9x[j], "x86") == 1 &&
                  strstr(inf(&fs), "HKR,,NTMPDriver,,vendor.sys" N) &&
                  find(&fs, "/out/disk/drivers/vendor.sys"));
            clear(&fs);
        }
    }
}

static void pci_aspm_package_9x(void)
{
    static const char *const targets[] = {"w95", "w98se"};
    const char *written;
    size_t i;
    Fs fs;

    for (i = 0; i < COUNT(targets); ++i) {
        aspm_fixture(&fs, "Include=machine.inf,netvwifibus.inf\nNeeds=PciASPMOptIn",
                     "NdisMRegisterMiniport");
        aspm_package_sibling(&fs, "/in/machine.inf", "");
        string_file(&fs, "/in/netvwifibus.inf", "[PciASPMOptIn]" N "AddReg=ASPM.Reg" N
                    "[ASPM.Reg]" N "HKR,,PackageASPM,0,yes" N);
        CHECK(targets[i], target(&fs, targets[i], "x86") != 2 &&
              strstr(inf(&fs), "HKR,,NTMPDriver,,vendor.sys" N));
        written = inf(&fs);
        CHECK("9x keeps both package Includes for the unverified ASPM Needs",
              strstr(written, "Include=machine.inf,netvwifibus.inf" N) &&
              strstr(written, "Needs=PciASPMOptIn" N) &&
              strstr(report(&fs), "W7 Needs not known on target: PciASPMOptIn" N));
        clear(&fs);
    }
}

static void aspm_vendor_registration(void)
{
    static const char include[] = "machine.inf,netvwifibus.inf,wdmaudio.inf";
    static const char *const targets[] = {"w95", "w98se", "me", "xp"};
    static const char *const names[] = {"WDMAUDIO.Registration.Vendor", "VendorConfig"};
    char needs[96], directives[160], provider[160];
    Fs fs;
    size_t i, j;

    for (i = 0; i < COUNT(names); ++i) {
        sprintf(needs, "Needs=PciASPMOptIn,%s" N, names[i]);
        sprintf(directives, "Include=%s" N "%s", include, needs);
        sprintf(provider, "Needs=%s" N "[%s]" N "AddReg=Vendor.Reg" N
                "[Vendor.Reg]" N "HKR,,VendorSetting,0,yes" N, names[i], names[i]);
        for (j = 0; j < COUNT(targets); ++j) {
            aspm_fixture(&fs, directives, "NdisMRegisterMiniport");
            aspm_package_sibling(&fs, "/in/netvwifibus.inf", provider);
            CHECK(targets[j], target(&fs, targets[j], "x86") != 2 &&
                  strstr(inf(&fs), include) && strstr(inf(&fs), names[i]) &&
                  !strstr(inf(&fs), "PciASPMOptIn") &&
                  strstr(text(&fs, "/out/netvwifibus.inf"), "VendorSetting"));
            clear(&fs);

            if (j < COUNT(targets) - 1) {
                pci_aspm_fixture(&fs, include, needs);
                CHECK(targets[j], target(&fs, targets[j], "x86") == 1 &&
                      strstr(inf(&fs), "HKR,,NTMPDriver,,radio.sys" N) &&
                      strstr(report(&fs), "W7 Needs not known on target:"));
                clear(&fs);
            }
        }
    }
}

static const char *const matrix_includes[] = {
    "machine.inf", "netvwifibus.inf", "wdmaudio.inf", "ks.inf", "other.inf"
};
static const char *const matrix_needs[] = {
    "PciASPMOptIn", "PciASPMOptOut", "VWiFiBus.CopyFiles", "KS.Registration",
    "WDMAUDIO.Registration", "WDMAUDIO.Registration.NT",
    "WDMAUDIO.Registration.Vendor", "VendorConfig"
};
enum {
    MATRIX_MACHINE = 1, MATRIX_VWIFI = 2, MATRIX_AUDIO = 4, MATRIX_KS = 8
};

enum {
    MATRIX_ASPM_IN = 1, MATRIX_ASPM_OUT = 2, MATRIX_VWIFI_NEED = 4
};

static const struct {
    const char *name;
    int win9x;
} matrix_targets[] = {
    {"xp", 0}, {"w2k", 0}, {"w95", 1}, {"w98se", 1}, {"me", 1}
};

typedef struct {
    unsigned total, written, refused;
} MatrixCounts;

static unsigned matrix_fields(const char *section, const char *key,
                              const char *const *names, size_t count)
{
    unsigned fields = 0;
    const char *line;
    size_t key_len = strlen(key);
    for (line = section; *line; ) {
        const char *end = strstr(line, N);
        if (!end)
            end = line + strlen(line);
        if ((size_t)(end - line) > key_len && !strncasecmp(line, key, key_len)) {
            const char *field = line + key_len;
            while (field < end && *field == ' ')
                ++field;
            if (field < end && *field++ == '=') {
                while (field < end) {
                    const char *comma = field;
                    const char *last;
                    size_t i;
                    while (comma < end && *comma != ',')
                        ++comma;
                    while (field < comma && *field == ' ')
                        ++field;
                    last = comma;
                    while (last > field && last[-1] == ' ')
                        --last;
                    for (i = 0; i < count; ++i)
                        if ((size_t)(last - field) == strlen(names[i]) &&
                            !strncasecmp(field, names[i], last - field))
                            fields |= 1U << i;
                    field = comma < end ? comma + 1 : end;
                }
            }
        }
        line = *end ? end + sizeof(N) - 1 : end;
    }
    return fields;
}

static void matrix_fixture(Fs *fs, const char *includes, const char *needs,
                           const char *local)
{
    char directives[384] = "", input[sizeof(BASIC) + sizeof(directives) + 96];
    if (*includes)
        sprintf(directives, "iNcLuDe=%s" N, includes);
    if (*needs)
        sprintf(directives + strlen(directives), "nEeDs=%s" N, needs);
    if (*local)
        sprintf(directives + strlen(directives), "[%s]" N "AddReg=Matrix.Reg" N
                "[Matrix.Reg]" N "HKR,,LocalNeed,0,yes" N, local);
    setup(fs);
    sprintf(input, "%sAddReg=Matrix.Install.Reg" N "%s"
            "[Matrix.Install.Reg]" N "HKR,,Install,0,yes" N, BASIC, directives);
    string_file(fs, "/in/dev.inf", input);
}

static void matrix_upper(char *out, const char *in)
{
    for (; *in; ++in, ++out)
        *out = (char)toupper((unsigned char)*in);
    *out = 0;
}

static void matrix_case(const char *includes, unsigned input_includes, const char *needs,
                        unsigned input_needs, const char *local,
                        unsigned local_bit, MatrixCounts *counts)
{
    static const unsigned providers[] = {
        MATRIX_MACHINE, MATRIX_MACHINE, MATRIX_VWIFI, MATRIX_KS, MATRIX_AUDIO, MATRIX_AUDIO, 0, 0
    };
    char upper_includes[96], upper_needs[128], upper_local[32], label[352];
    size_t i, j;
    Fs fs;

    matrix_upper(upper_includes, includes);
    matrix_upper(upper_needs, needs);
    matrix_upper(upper_local, local);
    /* Every matrix target is pre-Vista and the fixture uses inbox machine.inf. */
    for (i = 0; i < COUNT(matrix_targets); ++i) {
        const char *target_name = matrix_targets[i].name;
        unsigned external_needs = input_needs & ~local_bit;
        unsigned drop_needs = MATRIX_ASPM_IN | local_bit;
        int inbox_opt_in = (input_includes & MATRIX_MACHINE) &&
                           (external_needs & MATRIX_ASPM_IN) && !(input_needs & MATRIX_ASPM_OUT);
        int rc, repeat_rc;
        char *written;
        const char *install;
        unsigned out_includes, out_needs;

        sprintf(label, "matrix %s Include=%s Needs=%s local=%s", target_name, includes, needs, local);
        matrix_fixture(&fs, includes, needs, local);
        rc = target(&fs, target_name, "x86");
        ++counts[i].total;
        if (rc == 2)
            ++counts[i].refused;
        CHECK(label, rc == 0 || rc == 1 || rc == 3 || rc == 2);
        CHECK(label, (*inf(&fs) != 0) == (rc != 2));
        written = dupstr(inf(&fs));
        if (*written) {
            ++counts[i].written;
            install = section_of(written, "Install");
            CHECK(label, *install);
            out_includes = matrix_fields(install, "Include", matrix_includes, COUNT(matrix_includes));
            out_needs = matrix_fields(install, "Needs", matrix_needs, COUNT(matrix_needs));
            if (local_bit & MATRIX_ASPM_IN) {
                CHECK(label, out_needs & MATRIX_ASPM_IN);
                CHECK(label, strstr(section_of(written, local), "AddReg=Matrix.Reg" N));
                CHECK(label, strstr(section_of(written, "Matrix.Reg"), "HKR,,LocalNeed,0,yes" N));
            }
            if (inbox_opt_in) {
                CHECK(label, !(out_needs & MATRIX_ASPM_IN));
                CHECK(label, !(out_needs & ~local_bit) || out_includes);
                if (matrix_targets[i].win9x && (input_includes & MATRIX_VWIFI))
                    drop_needs |= MATRIX_VWIFI_NEED;
                if (!(input_needs & ~drop_needs))
                    CHECK(label, !(out_includes & MATRIX_MACHINE));
                for (j = 2; j < COUNT(matrix_needs); ++j) {
                    unsigned bit = 1U << j;
                    unsigned provider = providers[j] & input_includes;
                    if ((external_needs & bit) && !provider) {
                        CHECK(label, out_needs & bit);
                        CHECK(label, (out_includes & input_includes) == input_includes);
                    }
                    if ((out_needs & external_needs & bit) && provider)
                        CHECK(label, out_includes & provider);
                }
            }
        }
        clear(&fs);

        if (*written) {
            matrix_fixture(&fs, includes, needs, local);
            repeat_rc = target(&fs, target_name, "x86");
            CHECK(label, rc == repeat_rc && !strcmp(written, inf(&fs)));
            clear(&fs);
        }

        matrix_fixture(&fs, upper_includes, upper_needs, upper_local);
        repeat_rc = target(&fs, target_name, "x86");
        CHECK(label, rc == repeat_rc && !strcasecmp(written, inf(&fs)));
        clear(&fs);
        free(written);
    }
}

static void matrix_needs_list(const char *includes, unsigned input_includes,
                              const size_t *order, size_t count, int empty,
                              MatrixCounts *counts)
{
    char needs[128] = "";
    unsigned input_needs = 0;
    size_t i;
    for (i = 0; i < count; ++i) {
        sprintf(needs + strlen(needs), "%s%s", i ? (empty && i == 1 ? ",," : ",") : "",
                matrix_needs[order[i]]);
        input_needs |= 1U << order[i];
    }
    if (empty && count == 1)
        strcat(needs, ",");
    matrix_case(includes, input_includes, needs, input_needs, "", 0, counts);
    if (count && order[0] != 1)
        matrix_case(includes, input_includes, needs, input_needs,
                    matrix_needs[order[0]], 1U << order[0], counts);
}

/* Include subsets up to three names and sampled three-element Needs lists. */
static void include_needs_matrix(void)
{
    MatrixCounts counts[COUNT(matrix_targets)] = {{0}};
    unsigned subset;
    size_t i, j, k, count, order[3];
    char includes[96];

    for (subset = 0; subset < (1U << COUNT(matrix_includes)); ++subset) {
        includes[0] = 0;
        count = 0;
        for (i = 0; i < COUNT(matrix_includes); ++i)
            if (subset & (1U << i))
                sprintf(includes + strlen(includes), "%s%s", count++ ? "," : "", matrix_includes[i]);
        if (count > 3)
            continue;
        matrix_needs_list(includes, subset, order, 0, 0, counts);
        for (i = 0; i < COUNT(matrix_needs); ++i) {
            order[0] = i;
            matrix_needs_list(includes, subset, order, 1, 0, counts);
            if ((1U << i) & (MATRIX_ASPM_IN | MATRIX_ASPM_OUT))
                matrix_needs_list(includes, subset, order, 1, 1, counts);
            for (j = 0; j < COUNT(matrix_needs); ++j) {
                if (i == j)
                    continue;
                order[1] = j;
                matrix_needs_list(includes, subset, order, 2, 0, counts);
                matrix_needs_list(includes, subset, order, 2, 1, counts);
                /* Distribute three-name lists across the Include subsets. */
                k = (i + j + subset) % COUNT(matrix_needs);
                if (i < j && j < k) {
                    order[2] = k;
                    matrix_needs_list(includes, subset, order, 3, 0, counts);
                }
            }
        }
    }
    for (i = 0; i < COUNT(matrix_targets); ++i) {
        char label[64];
        sprintf(label, "Include/Needs matrix %s", matrix_targets[i].name);
        printf("%s: %u total, %u written, %u refused\n",
               label, counts[i].total, counts[i].written, counts[i].refused);
        CHECK(label, counts[i].written == counts[i].total && !counts[i].refused);
    }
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
                  strstr(inf(&fs), "CopyFiles = DriverFiles,CopyFiles_NCPA32,@direct.dat,External.Copy"));
            CHECK("W14 reports dropping the framework coinstaller from CopyFiles",
                  strstr(report(&fs), "W14 [I] CopyFiles = DriverFiles, CopyFiles_NCPA32, @WdfCoInstaller01011.dll"));
            CHECK("W22 retains the property page payload and its source rows",
                  strstr(inf(&fs), "CopyFiles_NCPA32") && strstr(inf(&fs), "NETw4c32.dll = 1" N) &&
                  strstr(inf(&fs), "NETw4r32.dll = 1" N) && find(&fs, "/out/NETw4c32.dll") &&
                  find(&fs, "/out/NETw4r32.dll") && find(&fs, "/out/w.sys"));
            CHECK("W9 the surviving loader registration uses the WDM loader",
                  strstr(inf(&fs), "HKR,,DevLoader,,*ntkern" N) &&
                  strstr(inf(&fs), "HKR,,NTMPDriver,,w.sys" N));
        } else {
            CHECK("W22 the NT package retains its property page files and registration",
                  strstr(inf(&fs), "[CopyFiles_NCPA32]") && strstr(inf(&fs), "EnumPropPages32") &&
                  find(&fs, "/out/NETw4c32.dll") && find(&fs, "/out/NETw4r32.dll"));
        }
        clear(&fs);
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

static void usbd_9x_exports(void)
{
    /* The import lists are those of the shipped drivers: FTDI's FTDIBUS.SYS
     * and FTSERIAL.SYS, and Microsoft's USBSTOR.SYS and USBAUTH.SYS of the
     * Windows 98 SE USB mass storage update. */
    const char *const ftdi[] = {
        "USBD_CreateConfigurationRequest", "USBD_GetUSBDIVersion",
        "_USBD_ParseConfigurationDescriptorEx@28"
    };
    const char *const usbstor[] = {"_USBD_CreateConfigurationRequestEx@8"};
    const char *const usbauth[] = {
        "_USBD_ParseConfigurationDescriptorEx@28", "_USBD_CreateConfigurationRequestEx@8"
    };
    const char *const plain[] = {"USBD_ParseConfigurationDescriptorEx"};
    const char *const hc_filter[] = {"USBD_RegisterHcFilter"};
    const char *const hc_filter_decorated[] = {"_USBD_RegisterHcFilter@8"};
    const char *const hid[] = {"HidRegisterMinidriver"};
    const char *const drmk[] = {"DllInitialize"};
    const char *const unknown[] = {"USBD_NoSuchCall"};
    const char *const systems[] = {"w98", "w98se", "me"};
    unsigned char b[1536];
    size_t i;
    Fs fs;

    for (i = 0; i < COUNT(systems); ++i) {
        const char *const *lists[] = {ftdi, usbstor, usbauth};
        const size_t counts[] = {COUNT(ftdi), COUNT(usbstor), COUNT(usbauth)};
        size_t j;
        /* The decorated forms are exported by all three editions. */
        for (j = 0; j < COUNT(counts); ++j) {
            setup(&fs);
            string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
            image(b, 0, "usbd.sys", lists[j], counts[j], 0);
            item(&fs, "/in/driver.sys", b, sizeof(b));
            CHECK("shipped USBD imports resolve on every 98 family edition",
                  target(&fs, systems[i], "x86") == 0 &&
                  !strstr(report(&fs), "I8 missing:") && !strstr(report(&fs), "I8 not checked:") &&
                  strstr(report(&fs), "I2 native: usbd.sys!"));
            clear(&fs);
        }
        /* Plain USBD_ParseConfigurationDescriptorEx is exported by Me only. */
        setup(&fs);
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        image(b, 0, "usbd.sys", plain, COUNT(plain), 0);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        if (i == 2)
            CHECK("Me exports the plain USBD_ParseConfigurationDescriptorEx",
                  target(&fs, systems[i], "x86") == 0 &&
                  strstr(report(&fs), "I2 native: usbd.sys!USBD_ParseConfigurationDescriptorEx" N) &&
                  !strstr(report(&fs), "I8 missing:"));
        else
            CHECK("98 and 98 SE do not export the plain USBD_ParseConfigurationDescriptorEx",
                  target(&fs, systems[i], "x86") == 1 &&
                  strstr(report(&fs), "I8 missing: usbd.sys!USBD_ParseConfigurationDescriptorEx" N));
        clear(&fs);
        /* USBD_RegisterHcFilter: plain on 98 and Me, decorated only on 98 SE. */
        setup(&fs);
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        image(b, 0, "usbd.sys", hc_filter, COUNT(hc_filter), 0);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        CHECK("plain USBD_RegisterHcFilter: 98 and Me export it, 98 SE does not",
              target(&fs, systems[i], "x86") == (i == 1 ? 1 : 0));
        clear(&fs);
        setup(&fs);
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        image(b, 0, "usbd.sys", hc_filter_decorated, COUNT(hc_filter_decorated), 0);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        CHECK("decorated _USBD_RegisterHcFilter@8: 98 SE only",
              target(&fs, systems[i], "x86") == (i == 1 ? 0 : 1));
        clear(&fs);
        /* A name no edition exports is missing, not "not checked". */
        setup(&fs);
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        image(b, 0, "usbd.sys", unknown, COUNT(unknown), 0);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        CHECK("an unknown USBD name is missing on the 98 family",
              target(&fs, systems[i], "x86") == 1 &&
              strstr(report(&fs), "I8 missing: usbd.sys!USBD_NoSuchCall" N) &&
              !strstr(report(&fs), "I8 not checked:"));
        clear(&fs);
        /* DRMK.SYS is Me's; the other editions have no such module, so its names are missing. */
        setup(&fs);
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        image(b, 0, "drmk.sys", drmk, COUNT(drmk), 0);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        if (i == 2)
            CHECK("DRMK.SYS is native on Me",
                  target(&fs, systems[i], "x86") == 0 &&
                  strstr(report(&fs), "I2 native: drmk.sys!DllInitialize" N));
        else
            CHECK("DRMK.SYS is missing on 98 and 98 SE, not 'not checked'",
                  target(&fs, systems[i], "x86") == 1 &&
                  strstr(report(&fs), "I8 missing: drmk.sys!DllInitialize" N) &&
                  !strstr(report(&fs), "I8 not checked:"));
        clear(&fs);
        /* HIDCLASS.SYS is a PE module of every edition. */
        setup(&fs);
        string_file(&fs, "/in/dev.inf", BASIC "CopyFiles=@driver.sys" N);
        image(b, 0, "hidclass.sys", hid, COUNT(hid), 0);
        item(&fs, "/in/driver.sys", b, sizeof(b));
        CHECK("HidRegisterMinidriver is native on the 98 family",
              target(&fs, systems[i], "x86") == 0 &&
              strstr(report(&fs), "I2 native: hidclass.sys!HidRegisterMinidriver" N));
        clear(&fs);
    }
}

/* /plan: INFCONV.PLN, what Info and HOSTCTL install the package from
 * (record 0197). */
static void plan_file(void)
{
    const char *args[] = {"infconvc", "/in", "/os", "nt351", "/arch", "x86", "/out", "/out", "/plan"};
    const char *plain[] = {"infconvc", "/in", "/os", "nt351", "/arch", "x86", "/out", "/out"};
    const char *again[] = {"infconvc", "/out", "/os", "nt351", "/arch", "x86", "/out", "/twice", "/plan"};
    const char *me[] = {"infconvc", "/in", "/os", "me", "/arch", "x86", "/out", "/out", "/plan"};
    static const char two[] = "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[SourceDisksNames]" N "1=Disk,,," N "[SourceDisksFiles]" N "one.sys=1,x86" N
        "[Manufacturer]" N "V=M" N "[M]" N "%First%=A,PCI\\VEN_1&DEV_1" N "Second=B,PCI\\VEN_1&DEV_2" N "Third=A,PCI\\VEN_1&DEV_3" N
        "[A]" N "CopyFiles=@one.sys" N "[A.Services]" N "AddService=One,2,OneS" N "[OneS]" N "ServiceBinary=%12%\\one.sys" N
        "[B]" N "CopyFiles=F" N "[F]" N "two.sys,other.sys" N "[B.Services]" N "AddService=Two,2,TwoS" N "[TwoS]" N "ServiceBinary=%12%\\two.sys" N
        "[DestinationDirs]" N "DefaultDestDir=12" N "F=12" N "[Strings]" N "First=\"First\tdevice\"" N;
    unsigned char b[4096];
    const char *p;
    Fs fs;
    static const char *const names[] = { "Imaginary" };
    image(b, 0, "ntoskrnl.exe", names, 1, 0);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", two);
    item(&fs, "/in/x86/one.sys", b, sizeof(b));
    item(&fs, "/in/other.sys", b, sizeof(b));
    CHECK("/plan converts as without it", run(&fs, NULL, NULL, COUNT(args), args) == 1);
    p = text(&fs, "/out/INFCONV.PLN");
    CHECK("/plan tells the target and the result", strstr(p, "plan=1" N "target=nt351-x86" N "result=1" N) == p);
    CHECK("/plan names each device's driver", strstr(p, "model=One\tx86") && strstr(p, "one.sys\tdev.inf\tdev.inf|M|") &&
          strstr(p, "\tPCI\\VEN_1&DEV_1\tFirst device" N) && occurrences(p, "model=One\t") == 2);
    CHECK("/plan has a renamed driver under its own name", strstr(p, "model=Two\tHOSTED/two.sys\t") &&
          text(&fs, "/out/HOSTED/two.sys")[0] == 'M');
    CHECK("/plan has the missing functions", strstr(p, "missing=") && strstr(p, "Imaginary" N));
    CHECK("/plan again from the package", run(&fs, NULL, NULL, COUNT(again), again) == 1 &&
          !strcmp(text(&fs, "/twice/dev.inf"), text(&fs, "/out/dev.inf")));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", two);
    item(&fs, "/in/x86/one.sys", b, sizeof(b));
    item(&fs, "/in/other.sys", b, sizeof(b));
    CHECK("no plan without /plan", run(&fs, NULL, NULL, COUNT(plain), plain) == 1 && !find(&fs, "/out/INFCONV.PLN") &&
          !find(&fs, "/out/HOSTED/two.sys"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", two);
    item(&fs, "/in/x86/one.sys", b, sizeof(b));
    item(&fs, "/in/other.sys", b, sizeof(b));
    run(&fs, NULL, NULL, COUNT(me), me);
    CHECK("/plan for Windows Me names no file", strstr(text(&fs, "/out/INFCONV.PLN"), "target=me-x86" N) &&
          strstr(text(&fs, "/out/INFCONV.PLN"), "model=One\t\tdev.inf\t"));
    clear(&fs);
    /* A list named with another system's suffix, as an INF may do: its
     * source is still the driver's. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[SourceDisksNames]" N "1=Disk,,," N "[SourceDisksFiles]" N "other.sys=1" N
        "[Manufacturer]" N "V=M" N "[M]" N "Second=B,PCI\\VEN_1&DEV_2" N "[B]" N "CopyFiles=F.NTamd64" N "[F.NTamd64]" N "two.sys,other.sys" N
        "[B.Services]" N "AddService=Two,2,TwoS" N "[TwoS]" N "ServiceBinary=%12%\\two.sys" N "[DestinationDirs]" N "DefaultDestDir=12" N);
    item(&fs, "/in/other.sys", b, sizeof(b));
    run(&fs, NULL, NULL, COUNT(args), args);
    CHECK("/plan has the source from a list of any suffix",
          strstr(text(&fs, "/out/INFCONV.PLN"), "model=Two\tHOSTED/two.sys\t") && text(&fs, "/out/HOSTED/two.sys")[0] == 'M');
    clear(&fs);
    /* A file in a folder under another name, a packed one, and the name
     * HOSTED/two.sys taken by the package itself. */
    setup(&fs);
    string_file(&fs, "/in/dev.inf", "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[SourceDisksNames]" N "1=Disk,,," N "[SourceDisksFiles]" N "other.sys=1,x86" N "pack.sy_=1" N "two.sys=1,HOSTED" N
        "[Manufacturer]" N "V=M" N "[M]" N "First=A,PCI\\VEN_1&DEV_1" N "Second=B,PCI\\VEN_1&DEV_2" N
        "[A]" N "CopyFiles=F" N "[F]" N "two.sys,other.sys" N "x.bin,two.sys" N "[A.Services]" N "AddService=Two,2,TwoS" N "[TwoS]" N "ServiceBinary=%12%\\two.sys" N
        "[B]" N "CopyFiles=G" N "[G]" N "last.sys,pack.sy_" N "[B.Services]" N "AddService=Last,2,LastS" N "[LastS]" N "ServiceBinary=%12%\\last.sys" N
        "[DestinationDirs]" N "DefaultDestDir=12" N "F=12" N "G=12" N);
    item(&fs, "/in/x86/other.sys", b, sizeof(b));
    item(&fs, "/in/HOSTED/two.sys", "own", 3);
    item(&fs, "/in/pack.sy_", "packed", 6);
    run(&fs, NULL, NULL, COUNT(args), args);
    p = text(&fs, "/out/INFCONV.PLN");
    CHECK("/plan does not take a file of the package for the renamed one", strstr(p, "model=Two\tHOSTED1/two.sys\t") &&
          text(&fs, "/out/HOSTED1/two.sys")[0] == 'M');
    CHECK("/plan has a packed file under the name HOSTCTL looks for", strstr(p, "model=Last\tHOSTED/last.sys\t") &&
          !strcmp(text(&fs, "/out/HOSTED/last.sy_"), "packed"));
    clear(&fs);
    setup(&fs);
    string_file(&fs, "/in/dev.inf", "[Version]" N "Signature=\"$Windows NT$\"" N "Class=MEDIA" N
        "[SourceDisksNames]" N "1=Disk,,," N "[SourceDisksFiles]" N "one.sy_=1,x86" N "one.sys=1,x86" N
        "[Manufacturer]" N "V=M" N "[M]" N "First=A,PCI\\VEN_1&DEV_1" N
        "[A]" N "CopyFiles=F" N "[F]" N "one.sys,one.sy_" N "x.bin,one.sys" N "[A.Services]" N "AddService=One,2,OneS" N "[OneS]" N "ServiceBinary=%12%\\one.sys" N
        "[DestinationDirs]" N "DefaultDestDir=12" N "F=12" N);
    item(&fs, "/in/x86/one.sy_", "packed", 6);
    item(&fs, "/in/x86/one.sys", "other", 5);
    run(&fs, NULL, NULL, COUNT(args), args);
    p = text(&fs, "/out/INFCONV.PLN");
    CHECK("/plan has a packed file in a folder of its own", strstr(p, "model=One\tHOSTED/one.sys\t") &&
          !strcmp(text(&fs, "/out/HOSTED/one.sy_"), "packed"));
    clear(&fs);
}

int main(void)
{
    reading();
    selection();
    hw_filters_9x();
    copied_filters_95();
    nt_filters_9x();
    nt_filters_9x_own();
    nt_filters_9x_two();
    nt_filters_9x_wide(9);
    nt_filters_9x_wide(17);
    nt_filters_9x_order();
    nt_filters_9x_round();
    nt_filters_9x_many();
    vxd_compressed();
    driver_compressed();
    exclude_from_select();
    exact_rewrite();
    rewriting();
    package();
    package_disk_paths();
    imports();
    network_imports();
    athr_import_names();
    wmilib_names();
    win95_kernel_import_names();
    wdm_audio_98_inf();
    usbd_9x_exports();
    wdm600_import_names();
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
    virtual_wifi_9x();
    pci_aspm_opt_in();
    pci_aspm_local();
    source_disks_and_copy_flags_9x();
    catalog_9x();
    names_83_9x();
    names_83_review();
    w23_registry();
    pci_aspm_paths();
    pci_aspm_package();
    pci_aspm_opt_out_package();
    pci_aspm_opt_out_virtual_wifi();
    pci_aspm_local_virtual_wifi();
    pci_aspm_package_9x();
    aspm_vendor_registration();
    include_needs_matrix();
    renamed_vendor_sections();
    renamed_win_install();
    empty_and_page_lists_9x();
    plan_file();
    commented_models();
    long_section_before_commented_model();
    printf("INF converter: %u checks, %u failures\n", checks, errors);
    return errors != 0;
}
