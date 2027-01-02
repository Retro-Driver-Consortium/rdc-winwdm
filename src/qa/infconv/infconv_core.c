/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "infconv_core.h"
#include "drvnames.h"
#include "../../include/rdckver.h"
#include "../../rt/wkrt.h"
#include "../../rt/rtsha256.h"
#include <limits.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#ifndef INFCONV_BUILD
#define INFCONV_BUILD "unversioned"
#endif

#ifndef WK_KIT_VERSION
#define WK_KIT_VERSION 1.3
#endif
#define TOOL "RDC INF Converter"
/* installer/release.py takes a program for this version's by this text. */
#define TOOL_KIT TOOL ", kit "
static const char toolVersion[] = TOOL_KIT WK_KIT_STRINGIFY(WK_KIT_VERSION);
const char *const InfConvVersion = toolVersion + sizeof(TOOL_KIT) - 1;
const char InfConvBuild[] = INFCONV_BUILD;

enum { NT31, NT35, NT351, NT4, W95, W98, W98SE, ME, W2K, XP, WS03,
       VISTA, W7, W8, W81, W10 };
const InfConvTarget InfConvTargets[] = {
    {"nt31", "Windows NT 3.1", 3, 10, 0, 0, 0, 1},
    {"nt35", "Windows NT 3.50", 3, 50, 0, 0, 0, 1},
    {"nt351", "Windows NT 3.51", 3, 51, 0, 0, 0, 1},
    {"nt4", "Windows NT 4.0", 4, 0, 0, 0, 0, 1},
    {"w95", "Windows 95 (retail and OSR2)", 4, 0, 0, 0, 0, 0},
    {"w98", "Windows 98", 4, 10, 0, 0, 0, 0},
    {"w98se", "Windows 98 Second Edition", 4, 10, 2222, 0, 0, 0},
    {"me", "Windows Me", 4, 90, 0, 0, 0, 0},
    {"w2k", "Windows 2000", 5, 0, 0, 0, 0, 1},
    {"xp", "Windows XP", 5, 1, 0, 2, 1, 1},
    {"ws03", "Windows Server 2003", 5, 2, 0, 2, 1, 1},
    {"vista", "Windows Vista / Server 2008", 6, 0, 0, 0, 1, 1},
    {"w7", "Windows 7 / Server 2008 R2", 6, 1, 0, 1, 1, 1},
    {"w8", "Windows 8", 6, 2, 0, 2, 1, 1},
    {"w81", "Windows 8.1", 6, 3, 0, 3, 1, 1},
    {"w10", "Windows 10 and later", 10, 0, 0, 0, 1, 1}
};
const size_t InfConvTargetCount = COUNT(InfConvTargets);

typedef union { void *pointer; size_t size; double real; } Align;
typedef struct Block Block;
struct Block {
    Block *next;
    size_t used, cap;
    Align data[1];
};
typedef struct {
    Block *head;
    int failed;
} Arena;
typedef struct {
    char *s;
    size_t n, cap;
    int failed;
} Buffer;
typedef struct {
    const char *key;
    void *value;
} Entry;
typedef struct {
    Entry *items;
    size_t cap, count;
    int sensitive;
} Map;

typedef struct File File;
struct File {
    File *next;
    const char *path;
    const unsigned char *data;
    size_t size;
    int from_io, image;
    int told;           /* I1 has said that it is compressed: 1 as a driver, 2 as a VxD */
};

typedef struct Created Created;
struct Created {
    Created *next;
    const char *path;
    int folder;
};

typedef struct {
    const InfConvIO *io;
    Arena mem;
    Map files, modules, skipped, imports, renamed;
    /* P8: folders of the output checked and held (pin) for this run. */
    Map held;
    Created *created;
    File *first, **last;
    Buffer report, missing, console, log;
    const char *input, *out, *extra;
    /* W17 or P8: why the run refuses, when it has a reason to name. */
    const char *refusal;
    int os, x64, profile, running, quiet, warning, unicode, out_ready, source;
    int logged, pinned;
    unsigned long build;
    /* S9: the hardware or compatible IDs chosen with /device (none chosen:
     * every device), and which of them a kept model line carried;
     * list_devices: /devices lists the devices and writes nothing. */
    const char **devices;
    char *device_hit, *device_model;
    size_t device_count;
    int list_devices;
    /* W22: the property page providers already reported. */
    Map providers;
    /* W23 on 9x: each long file name (lower case) to its 8.3 name, and
     * every file name (lower case) the package's INFs give or were given. */
    Map short83, taken83, folders83;
    /* S9: the INF names written Include lines name; whole: an included
     * INF is being converted whole, its output taking the place of one the
     * device choice cut. */
    Map included;
    int whole;
    /* /plan: INFCONV.PLN for the programs that install the package (record
     * 0197); the files whose driver has another name in the package. */
    Buffer planned;
    int plan, plan_kmdf, plan_net;
    struct Renamed *renames;
} Run;

typedef struct Renamed { struct Renamed *next; const char *source, *given, *file; } Renamed;

typedef struct Line Line;
struct Line {
    Line *next;
    const char *raw, *key;
    const char **fields;
    size_t count;
    unsigned long number;
    /* Where it was read: from the start of its first physical line to the
     * end of its last, before the line end (settle_9x patches the text). */
    size_t at, end;
    /* S10: a model line the INF has commented out, enabled for the device
     * chosen by its ID or its row. */
    int commented;
};

enum { OTHER, ADDREG, COPYLIST, MODELS, MANUFACTURER, CONTROL, VERSION,
       DESTINATIONS, STRINGS, SOURCES };
typedef struct Section Section;
/* A .HW section that names an AddReg section (index_filters). */
typedef struct Naming { struct Naming *next; Section *hw; } Naming;
struct Section {
    Section *next, *queued;
    const char *name, *output;
    size_t header_at, header_end;
    int headers, keep_empty;
    Section *install_parent;
    const char *install_suffix;
    Line *first, **last;
    Map keys;
    Buffer rewrite;
    /* W9 on 9x: the mark written in place of the loader section's name
     * until settle_9x names it on the converted INF. */
    const char *loader;
    int used, kind, fallback_probe, model_declared, has_models;
    /* W9 on 9x: the image named by the loader section. */
    const char *w9_image;
    /* /plan: the driver of the section on NT 3.1 to 4.0, or only its service. */
    const char *plan_service, *plan_source, *plan_image;
    int plan_cabinet;
    /* W9b on Windows 95 (record 0178): an install section on the hosted
     * audio route; for an AddReg section, how many entries of install
     * sections on that route name it, and whether a WinMM driver other
     * than WDMAUD.DRV is registered beside it. */
    int media95, media95_users, media95_native, shared95_noted;
    /* A service of the section gave its image (W9, W16). */
    int serviced;
    /* How many AddReg, DelReg and BitReg entries of the whole INF name it. */
    int reg95_refs;
    /* The AlsoInstall walk's visit mark and work list. */
    unsigned also95_mark;
    Section *also95_next;
    /* The visit mark of a walk through Needs, and who names this AddReg section. */
    unsigned needs_mark;
    Naming *named_by;
    int names_filters;                  /* 1 a line of it is a filter list, 2 none is, 0 not looked at */
    /* S5: reached as a models section, as an install section. */
    int models_role, install_role;
    /* S9: /devices has listed this models section (two [Manufacturer]
     * entries can name one). */
    int listed;

    /* Set once rewrite has written the section's lines; redo once they are
     * to be written again under a new kind. */
    int rewritten, redo;
};

/* A driver W16's steps have named: its file in the package, the name it gets
 * and its service's. */
typedef struct Hosted {
    const char *origin, *name, *service;
    struct Hosted *next;
} Hosted;

typedef struct Planned { struct Planned *next; Section *models, *install; Line *model; } Planned;

typedef struct {
    Run *run;
    Arena mem;
    Planned *planned, **planned_last;
    Map sections, ids, requested, model_outputs;
    Section *first, **last, *queue, **tail;
    /* The pass number of the last AlsoInstall walk (W9b). */
    unsigned also95_pass;
    unsigned needs_pass;
    /* index_filters: the .HW sections that are too deep or wide to follow. */
    Naming *named_by_any;
    int filters_indexed;
    /* The source of a 9x filter's file (copies_driver_9x); set apart when
     * a second copy brings another file under its name. */
    const char *filter_source, *filter_over;
    int filter_two;
    /* W9b: the registry sections' reg95_refs are counted. */
    int reg95_counted;
    /* source_file looks without reporting: the copy list reports. */
    int source_test;
    /* W16: the image the INF's first step hosts. */
    Hosted *hosted;
    /* The last source_path was a cabinet's member. */
    int source_cabinet;
    /* ascii_form and change measure without reporting (ascii_name). */
    int quiet;
    /* W19: every name the INF has or names, as written and as SETUPX reads
     * it, that an added section may not take (settle_9x). */
    Map reserved;
    int reserved_ready;
    /* W9 on 9x: loader marks written, and the reports that name them,
     * given once the names are (settle_9x). */
    size_t marks;
    struct Later *later, **later_last;
    /* A written section changed kind and is to be written again. */
    int redo;
    Section *strings, *local, *names[2], *sources[2];
    const Line *current;
    const char *inf;
    int encoding, probe, generic;
    size_t models, expansion_limit;
    /* S9: model lines left out because no chosen ID is on them. */
    size_t unchosen;
    /* S10: the physical line numbers of the commented-out model lines
     * enabled before the parse. */
    unsigned long *enabled;
    size_t enabled_count, enabled_cap;
} Inf;

/* How an INF was read (R1). */
enum { ANSI_TEXT = 1, UTF8_BOM = 8, UTF16_BOM = 16, UTF16_PLAIN = 17 };

static int ansi_text(Inf *in, Buffer *out, const char *text, int *loss);

static void *allocate(Arena *a, size_t size)
{
    Block *b;
    size_t units, cap;

    if (a->failed || size > (size_t)-1 - sizeof(Align))
        goto fail;
    units = (size + sizeof(Align) - 1) / sizeof(Align);
    if (!units)
        units = 1;
    b = a->head;
    if (!b || units > b->cap - b->used) {
        cap = units < 1024 ? 1024 : units;
        if (cap > ((size_t)-1 - sizeof(*b)) / sizeof(Align))
            goto fail;
        b = malloc(sizeof(*b) + (cap - 1) * sizeof(Align));
        if (!b)
            goto fail;
        b->next = a->head;
        b->used = 0;
        b->cap = cap;
        a->head = b;
    }
    b->used += units;
    return b->data + b->used - units;
fail:
    a->failed = 1;
    return NULL;
}

static void free_arena(Arena *a)
{
    while (a->head) {
        Block *b = a->head;
        a->head = b->next;
        free(b);
    }
}

static char *slice(Arena *a, const char *s, size_t n)
{
    char *p = allocate(a, n + 1);
    if (p) {
        memcpy(p, s, n);
        p[n] = 0;
    }
    return p;
}

static char *join(Arena *a, const char *left, const char *sep, const char *right)
{
    size_t l = strlen(left), s = strlen(sep), r = strlen(right);
    char *p = allocate(a, l + s + r + 1);
    if (p) {
        memcpy(p, left, l);
        memcpy(p + l, sep, s);
        memcpy(p + l + s, right, r + 1);
    }
    return p;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int compare(const char *a, const char *b)
{
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) {
        ++a;
        ++b;
    }
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}

static int equal(const char *a, const char *b)
{
    return a && b && compare(a, b) == 0;
}

static const char *starts(const char *value, const char *prefix)
{
    while (*prefix)
        if (lower((unsigned char)*value++) != lower((unsigned char)*prefix++))
            return NULL;
    return value;
}

static int ends(const char *value, const char *suffix)
{
    size_t n = strlen(value), s = strlen(suffix);
    return n >= s && equal(value + n - s, suffix);
}

static size_t hash(const char *s, int sensitive)
{
    size_t h = 2166136261UL;
    while (*s) {
        h ^= sensitive ? (unsigned char)*s : lower((unsigned char)*s);
        h *= 16777619UL;
        ++s;
    }
    return h;
}

static Entry *slot(const Map *m, const char *key)
{
    size_t i = hash(key, m->sensitive) & (m->cap - 1);
    while (m->items[i].key &&
           (m->sensitive ? strcmp(m->items[i].key, key) : compare(m->items[i].key, key)))
        i = (i + 1) & (m->cap - 1);
    return &m->items[i];
}

static void *get(const Map *m, const char *key)
{
    return m->cap && key ? slot(m, key)->value : NULL;
}

static int put(Arena *a, Map *m, const char *key, void *value)
{
    Entry *entry, *old;
    size_t i, cap;
    if (!key)
        return 0;
    if (m->cap && slot(m, key)->key)
        return 1;
    if (m->count >= m->cap / 2) {
        cap = m->cap ? m->cap * 2 : 16;
        if (cap < m->cap || cap > (size_t)-1 / sizeof(Entry)) {
            a->failed = 1;
            return 0;
        }
        entry = allocate(a, cap * sizeof(*entry));
        if (!entry)
            return 0;
        memset(entry, 0, cap * sizeof(*entry));
        old = m->items;
        i = m->cap;
        m->items = entry;
        m->cap = cap;
        while (i-- != 0)
            if (old[i].key)
                *slot(m, old[i].key) = old[i];
    }
    entry = slot(m, key);
    entry->key = key;
    entry->value = value;
    ++m->count;
    return 1;
}

static void append(Buffer *b, const char *s, size_t n)
{
    size_t cap;
    char *p;
    if (b->failed)
        return;
    if (n > (size_t)-1 - b->n - 1) {
        b->failed = 1;
        return;
    }
    if (b->n + n + 1 > b->cap) {
        cap = b->cap < 256 ? 256 : b->cap;
        while (cap < b->n + n + 1) {
            if (cap > (size_t)-1 / 2) {
                b->failed = 1;
                return;
            }
            cap *= 2;
        }
        p = malloc(cap);
        if (!p) {
            b->failed = 1;
            return;
        }
        if (b->n)
            memcpy(p, b->s, b->n);
        free(b->s);
        b->cap = cap;
        b->s = p;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void add(Buffer *b, const char *s)
{
    if (s)
        append(b, s, strlen(s));
    else
        b->failed = 1;
}

static void line(Buffer *b, const char *s)
{
    add(b, s);
    add(b, "\r\n");
}

static void ascii(Buffer *b, const char *text)
{
    const char *base = text;
    while (*text) {
        if ((unsigned char)*text < 32 || (unsigned char)*text > 126) {
            char escaped[5];
            append(b, base, (size_t)(text - base));
            sprintf(escaped, "\\x%02X", (unsigned)(unsigned char)*text);
            add(b, escaped);
            base = text + 1;
        }
        ++text;
    }
    append(b, base, (size_t)(text - base));
}

/* INFCONV.LOG: one "code: text" line from the pieces up to NULL. */
static void logv(Run *r, const char *code, ...)
{
    va_list a;
    const char *piece;
    add(&r->log, code);
    add(&r->log, ": ");
    va_start(a, code);
    while ((piece = va_arg(a, const char *)) != NULL)
        ascii(&r->log, piece);
    va_end(a);
    add(&r->log, "\r\n");
}

static void note(Run *r, int warning, const char *prefix, const char *detail)
{
    add(&r->report, prefix);
    ascii(&r->report, detail ? detail : "");
    add(&r->report, "\r\n");
    logv(r, warning ? "warning" : "info", prefix, detail ? detail : "", (char *)NULL);
    if (warning) {
        r->warning = 1;
        add(&r->console, prefix);
        line(&r->console, detail ? detail : "");
    }
}

static void change(Inf *in, const char *rule, const Section *s,
                   const char *before, const char *after, const char *why)
{
    Buffer *b = &in->run->report;
    char number[24];
    if (in->quiet)
        return;
    add(b, rule);
    add(b, " [");
    ascii(b, s->name);
    add(b, "] ");
    ascii(b, before ? before : "(added)");
    add(b, " -> ");
    ascii(b, after ? after : "dropped");
    add(b, " | ");
    line(b, why);
    if (before && in->current && in->current->number)
        sprintf(number, "%lu", in->current->number);
    else
        strcpy(number, "-");
    logv(in->run, "rule", rule, " ", in->inf, " [", s->name, "] line ", number, ": ",
         before ? before : "(added)", " -> ", after ? after : "dropped", " | ", why,
         (char *)NULL);
}

static int whitespace(char c)
{
    return c == ' ' || c == '\t';
}

static char *trim(char *s)
{
    char *end;
    while (whitespace(*s))
        ++s;
    end = s + strlen(s);
    while (end > s && whitespace(end[-1]))
        --end;
    *end = 0;
    return s;
}

/* The caller splits in place. Doubled quotes never end a quoted field. */
static char *delimiter(char *s, char mark)
{
    int quoted = 0;
    for (; *s; ++s) {
        if (*s == '"') {
            if (quoted && s[1] == '"')
                ++s;
            else
                quoted = !quoted;
        } else if (!quoted && *s == mark) {
            return s;
        }
    }
    return NULL;
}

static const char *unquote(Arena *a, const char *s)
{
    size_t n = strlen(s);
    char *dst, *out;
    if (n < 2 || s[0] != '"' || s[n - 1] != '"')
        return s;
    out = dst = allocate(a, n - 1);
    if (!out)
        return NULL;
    ++s;
    while (n-- > 2) {
        if (*s == '"' && s[1] == '"' && n > 2) {
            ++s;
            --n;
        }
        *dst++ = *s++;
    }
    *dst = 0;
    return out;
}

static int split(Inf *in, Line *l)
{
    char *text, *p, *q;
    size_t n, i;
    if (l->fields)
        return 1;
    text = slice(&in->mem, l->raw, strlen(l->raw));
    if (!text)
        return 0;
    p = delimiter(text, '=');
    if (p) {
        *p++ = 0;
        l->key = trim(text);
    } else {
        l->key = "";
        p = text;
    }
    n = 1;
    for (q = p; (q = delimiter(q, ',')) != NULL; ++q)
        ++n;
    l->fields = allocate(&in->mem, n * sizeof(*l->fields));
    if (!l->fields)
        return 0;
    l->count = n;
    for (i = 0; i < n; ++i) {
        q = delimiter(p, ',');
        if (q)
            *q++ = 0;
        l->fields[i] = trim(p);
        p = q;
    }
    return 1;
}

static const char *field(const Line *l, size_t i)
{
    return i < l->count ? l->fields[i] : "";
}

static Section *section(Inf *in, const char *name)
{
    return get(&in->sections, name);
}

static Section *new_section(Inf *in, const char *name)
{
    Section *s = section(in, name);
    if (s)
        return s;
    s = allocate(&in->mem, sizeof(*s));
    if (!s || !put(&in->mem, &in->sections, name, s))
        return NULL;
    memset(s, 0, sizeof(*s));
    s->name = s->output = name;
    s->last = &s->first;
    *in->last = s;
    in->last = &s->next;
    return s;
}

static unsigned word(const unsigned char *s)
{
    return s[0] | ((unsigned)s[1] << 8);
}

static unsigned long dword(const unsigned char *s)
{
    return word(s) | ((unsigned long)word(s + 2) << 16);
}

static char *utf8_put(char *p, unsigned long ch)
{
    if (ch < 0x80) {
        *p++ = (char)ch;
    } else if (ch < 0x800) {
        *p++ = (char)(0xc0 | (ch >> 6));
        *p++ = (char)(0x80 | (ch & 63));
    } else {
        if (ch >= 0x10000) {
            *p++ = (char)(0xf0 | (ch >> 18));
            *p++ = (char)(0x80 | ((ch >> 12) & 63));
        } else {
            *p++ = (char)(0xe0 | (ch >> 12));
        }
        *p++ = (char)(0x80 | ((ch >> 6) & 63));
        *p++ = (char)(0x80 | (ch & 63));
    }
    return p;
}

static unsigned long utf8_get(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned long ch = *p++;
    unsigned n, i;
    if (ch < 0x80) {
        *s = (const char *)p;
        return ch;
    }
    n = ch >= 0xf0 ? 3 : ch >= 0xe0 ? 2 : 1;
    if (ch < 0xc2 || ch > 0xf4)
        n = 0;
    ch &= 0x7f >> (n + 1);
    for (i = 0; i < n && (*p & 0xc0) == 0x80; ++i)
        ch = (ch << 6) | (*p++ & 63);
    *s = (const char *)p;
    if (!n || i != n || (n == 2 && ch < 0x800) || (n == 3 && ch < 0x10000) ||
        ch > 0x10ffff || (ch >= 0xd800 && ch <= 0xdfff))
        return 0xfffd;
    return ch;
}

/* Windows-1252's 0x80 to 0x9F, the code page an INF read as ANSI is
 * taken in when the front end gives no conversion. */
static const unsigned short cp1252[32] = {
    0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021,
    0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
    0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
    0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178
};

/* W17: the base letter of U+00C0 to U+017F, '?' where the character is
 * not a letter with an accent or other mark (ligatures, sharp s, thorn). */
static const char latin_base[] =
    "AAAAAA?CEEEEIIII" "DNOOOOO?OUUUUY??" "aaaaaa?ceeeeiiii" "dnooooo?ouuuuy?y"
    "AaAaAaCcCcCcCcDd" "DdEeEeEeEeEeGgGg" "GgGgHhHhIiIiIiIi" "Ii??JjKk?LlLlLlL"
    "lLlNnNnNn???OoOo" "OoOo??RrRrRrSsSs" "SsTtTtTtUuUuUuUu" "UuUuWwYyYZzZzZz?";

/* The readable ASCII for one code point; NULL for '?'. A typographic
 * double quote is "" inside a quoted run, where it reads as one quote,
 * and ' outside, where a lone " would open a run. */
static const char *ascii_for(unsigned long ch, int quoted)
{
    static char letter[2];
    if (ch == 0xae)
        return "(R)";
    if (ch == 0x2122)
        return "(TM)";
    if (ch == 0xa9)
        return "(C)";
    if (ch >= 0xc0 && ch <= 0x17f && latin_base[ch - 0xc0] != '?') {
        letter[0] = latin_base[ch - 0xc0];
        letter[1] = 0;
        return letter;
    }
    if (ch == 0xa0 || (ch >= 0x2000 && ch <= 0x200a) || ch == 0x202f ||
        ch == 0x205f || ch == 0x3000)
        return " ";
    if ((ch >= 0x2010 && ch <= 0x2015) || ch == 0x2212)
        return "-";
    if ((ch >= 0x2018 && ch <= 0x201b) || ch == 0x2032 || ch == 0x2039 || ch == 0x203a)
        return "'";
    if ((ch >= 0x201c && ch <= 0x201f) || ch == 0x2033 || ch == 0xab || ch == 0xbb)
        return quoted ? "\"\"" : "'";
    if (ch == 0x2026)
        return "...";
    return NULL;
}

/* UTF-16 code units to the UTF-8 held inside. A lone surrogate becomes
 * U+FFFD, written '?' (W17); a NUL ends the text, as SetupAPI reads it. */
static char *from_utf16(Inf *in, const unsigned char *data, size_t units,
                        const unsigned short *wide)
{
    char *text, *out;
    size_t i;
    unsigned long ch, next;
    if (units > ((size_t)-1 - 1) / 4)
        return NULL;
    text = out = allocate(&in->mem, units * 3 + 1);
    if (!text)
        return NULL;
    for (i = 0; i < units; ++i) {
        ch = wide ? wide[i] : word(data + 2 * i);
        if (!ch) {
            note(in->run, 1, "R1 text ends at a NUL character: ", in->inf);
            break;
        }
        if (ch >= 0xd800 && ch <= 0xdbff && i + 1 < units) {
            next = wide ? wide[i + 1] : word(data + 2 * i + 2);
            if (next >= 0xdc00 && next <= 0xdfff) {
                ch = 0x10000 + ((ch - 0xd800) << 10) + next - 0xdc00;
                ++i;
            }
        }
        if (ch >= 0xd800 && ch <= 0xdfff)
            ch = 0xfffd;
        out = utf8_put(out, ch);
    }
    *out = 0;
    return text;
}

static char *decode(Inf *in, const unsigned char *data, size_t n)
{
    const InfConvIO *io = in->run->io;
    unsigned short *wide;
    size_t i, count;
    char *text;

    if (n >= 2 && word(data) == 0xfeff) {
        in->encoding = UTF16_BOM;
        if (n % 2)
            note(in->run, 1, "R1 odd last byte of a UTF-16 INF ignored: ", in->inf);
        return from_utf16(in, data + 2, (n - 2) / 2, NULL);
    }
    /* No mark: UTF-16LE shows as zero high bytes under a section's '['
     * and the ASCII text after it; ANSI text has no zero byte. */
    if (n >= 4 && data[0] && !data[1] && data[2] && !data[3]) {
        in->encoding = UTF16_PLAIN;
        return from_utf16(in, data, n / 2, NULL);
    }
    if (n >= 3 && !memcmp(data, "\xef\xbb\xbf", 3)) {
        in->encoding = UTF8_BOM;
        data += 3;
        n -= 3;
        text = slice(&in->mem, (const char *)data, n);
        if (text && strlen(text) != n)
            note(in->run, 1, "R1 text ends at a NUL character: ", in->inf);
        return text;
    }
    in->encoding = ANSI_TEXT;
    for (i = 0; i < n && data[i] && data[i] < 0x80; ++i)
        ;
    if (i == n)
        return slice(&in->mem, (const char *)data, n);
    if (io->unicode) {
        if (!io->unicode(io->context, (const char *)data, n, NULL, 0, &count) ||
            count > (size_t)-1 / sizeof(*wide))
            return NULL;
        wide = malloc((count ? count : 1) * sizeof(*wide));
        if (!wide)
            return NULL;
        text = io->unicode(io->context, (const char *)data, n, wide, count, &count) ?
               from_utf16(in, NULL, count, wide) : NULL;
        free(wide);
        return text;
    }
    if (n > (size_t)-1 / sizeof(*wide))
        return NULL;
    wide = malloc((n ? n : 1) * sizeof(*wide));
    if (!wide)
        return NULL;
    for (i = 0; i < n; ++i)
        wide[i] = data[i] >= 0x80 && data[i] < 0xa0 ? cp1252[data[i] - 0x80] : data[i];
    text = from_utf16(in, NULL, n, wide);
    free(wide);
    return text;
}

/* W17: text in its plain ASCII form, each replacement listed with the
 * section, the input line (in->current) and the code point. */
static void ascii_form(Inf *in, const char *section_name, Buffer *b, const char *text,
                       int file_names)
{
    const char *p = text, *base = text, *put;
    unsigned long ch;
    int quoted = 0, changed = 0;
    char point[16], number[24], *tag;
    while (*p) {
        if (*p == '"') {
            if (quoted && p[1] == '"')
                ++p;
            else
                quoted = !quoted;
        }
        if ((unsigned char)*p < 0x80) {
            ++p;
            continue;
        }
        append(b, base, (size_t)(p - base));
        ch = utf8_get(&p);
        base = p;
        put = ascii_for(ch, quoted);
        add(b, put ? put : "?");
        if (in->quiet)
            continue;
        changed = 1;
        sprintf(point, "U+%04lX", ch);
        if (in->current && in->current->number)
            sprintf(number, "%lu", in->current->number);
        else
            strcpy(number, "-");
        tag = join(&in->mem, "line ", number, " ");
        add(&in->run->report, "W17 [");
        ascii(&in->run->report, section_name);
        add(&in->run->report, "] ");
        add(&in->run->report, tag ? tag : "");
        add(&in->run->report, point);
        add(&in->run->report, " -> ");
        line(&in->run->report, put ? put : "?");
        logv(in->run, "rule", "W17 ", in->inf, " [", section_name, "] line ", number,
             ": ", point, " -> ", put ? put : "?", " | plain ASCII form", (char *)NULL);
    }
    append(b, base, (size_t)(p - base));
    if (changed && file_names)
        note(in->run, 1, "W17 a file or folder name changed by the ASCII form: ",
             section_name);
}

static const char *number(Inf *in, const Line *l)
{
    char text[24];
    sprintf(text, "%lu", l ? l->number : 0UL);
    return slice(&in->mem, text, strlen(text));
}

static void out_line(Inf *in, Section *s, const char *text)
{
    if (!text) {
        s->rewrite.failed = 1;
        return;
    }
    if (in->run->unicode) {
        line(&s->rewrite, text);
        return;
    }
    ascii_form(in, s->name, &s->rewrite, text,
               s->kind == SOURCES || s->kind == COPYLIST || s->kind == DESTINATIONS);
    add(&s->rewrite, "\r\n");
}

static int parse(Inf *in, char *text)
{
    Section *s = NULL;
    char *read = text, *write = text;
    unsigned long number = 0, first;
    while (*read) {
        char *start = write;
        int more;
        size_t at = (size_t)(read - text), end;
        first = number + 1;
        do {
            int quoted = 0, comment = 0;
            char *physical = write;
            ++number;
            while (*read && *read != '\r' && *read != '\n') {
                if (!comment) {
                    if (*read == ';' && !quoted) {
                        comment = 1;
                    } else {
                        if (*read == '"') {
                            if (quoted && read[1] == '"')
                                *write++ = *read++;
                            else
                                quoted = !quoted;
                        }
                        *write++ = *read;
                    }
                }
                ++read;
            }
            end = (size_t)(read - text);
            if (*read == '\r')
                ++read;
            if (*read == '\n')
                ++read;
            while (write > physical && whitespace(write[-1]))
                --write;
            more = !quoted && write > physical && write[-1] == '\\' && *read;
            if (more) {
                --write;
                while (whitespace(*read))
                    ++read;
            }
        } while (more);
        *write++ = 0;
        start = trim(start);
        if (*start == '[') {
            char *bracket = strrchr(start, ']');
            if (bracket && !bracket[1]) {
                *bracket = 0;
                s = new_section(in, trim(start + 1));
                if (!s)
                    return 0;
                s->header_at = at;
                s->header_end = end;
                ++s->headers;
                continue;
            }
        }
        if (s && *start) {
            Line *l = allocate(&in->mem, sizeof(*l));
            if (!l)
                return 0;
            memset(l, 0, sizeof(*l));
            l->raw = start;
            l->number = first;
            l->at = at;
            l->end = end;
            *s->last = l;
            s->last = &l->next;
        }
    }
    return 1;
}

static const char *value(Inf *in, const char *text);

static Line *lookup(Inf *in, Section *s, const char *key)
{
    Line *l;
    int source;
    if (!s)
        return NULL;
    source = s == in->names[0] || s == in->names[1] ||
             s == in->sources[0] || s == in->sources[1];
    if (!s->keys.cap) {
        if (!put(&in->mem, &s->keys, "", s))
            return NULL;
        for (l = s->first; l; l = l->next) {
            if (!split(in, l))
                return NULL;
            if (*l->key)
                put(&in->mem, &s->keys, source ? value(in, l->key) :
                    unquote(&in->mem, l->key), l);
        }
    }
    return *key ? get(&s->keys, key) : NULL;
}

static int expand_into(Inf *in, Buffer *b, const char *text, Line **active,
                       unsigned depth, size_t *budget, int strict)
{
    const char *p, *end, *key, *value;
    Line *l;
    unsigned i;
    while ((p = strchr(text, '%')) != NULL) {
        if (!*budget || (size_t)(p - text) > in->expansion_limit - b->n)
            return 0;
        --*budget;
        append(b, text, (size_t)(p - text));
        if (p[1] == '%') {
            if (b->n == in->expansion_limit)
                return 0;
            add(b, "%");
            text = p + 2;
            continue;
        }
        end = strchr(p + 1, '%');
        if (!end) {
            text = p;
            break;
        }
        key = slice(&in->mem, p + 1, (size_t)(end - p - 1));
        if (!key)
            return 0;
        l = in->local ? lookup(in, in->local, key) : NULL;
        if (!l)
            l = lookup(in, in->strings, key);
        for (i = 0; i < depth && active[i] != l; ++i)
            ;
        if (l && i == depth && depth < 16) {
            active[depth] = l;
            value = unquote(&in->mem, field(l, 0));
            if (!value || !expand_into(in, b, value, active, depth + 1, budget, strict))
                return 0;
        } else {
            if (strict || (size_t)(end - p + 1) > in->expansion_limit - b->n)
                return 0;
            append(b, p, (size_t)(end - p + 1));
        }
        text = end + 1;
    }
    if (strlen(text) > in->expansion_limit - b->n)
        return 0;
    add(b, text);
    return !b->failed;
}

static const char *expand_text(Inf *in, const char *text, int strict)
{
    Buffer b = {0};
    Line *active[16];
    size_t budget = in->expansion_limit;
    const char *result = strict ? NULL : text;
    if (!text || !strchr(text, '%'))
        return text;
    if (expand_into(in, &b, text, active, 0, &budget, strict))
        result = slice(&in->mem, b.s, b.n);
    if (b.failed)
        in->mem.failed = 1;
    free(b.s);
    return result;
}

static const char *expand(Inf *in, const char *text)
{
    return expand_text(in, text, 0);
}

static const char *value(Inf *in, const char *text)
{
    const char *v = expand(in, unquote(&in->mem, text));
    return v ? v : "";
}


/* What FIELD of an AddReg line names, as HOSTCTL reads it: a string of
 * [Strings] stands for its whole line, commas too, and a field that names
 * several lists ends after 1023 characters. */
static const char *list_names(Inf *in, const char *field_text)
{
    enum { MOST = 1023 };
    const char *text = unquote(&in->mem, field_text), *p, *end, *key, *name, *result;
    Buffer b = {0};
    size_t i;
    Line *l;
    if (!text || !strchr(text, '%'))
        return text ? text : "";
    for (; *text && b.n <= MOST; text = end) {
        p = *text == '%' ? strchr(text + 1, '%') : NULL;
        end = p ? p + 1 : strchr(text + 1, '%');
        if (!end)
            end = text + strlen(text);
        key = slice(&in->mem, text, (size_t)(end - text));
        name = p && p > text + 1 ? slice(&in->mem, text + 1, (size_t)(p - text - 1)) : NULL;
        if (!key)
            break;
        l = name ? lookup(in, in->strings, name) : NULL;
        add(&b, l && l->count > 1 ? value(in, field(l, 0)) : value(in, key));
        for (i = 1; l && i < l->count && b.n <= MOST; ++i) {
            add(&b, ",");
            add(&b, value(in, field(l, i)));
        }
    }
    result = slice(&in->mem, b.n ? b.s : "", b.n > MOST && strchr(b.s, ',') ? MOST : b.n);
    if (b.failed)
        in->mem.failed = 1;
    free(b.s);
    return result ? result : "";
}

/* As in HOSTCTL, one field of an AddReg line can name several lists: each
 * gets a field of its own. The line's text stays as it is. */
static int name_lists(Inf *in)
{
    Section *s;
    Line *l;
    const char **fields, *names, *end;
    char *name;
    size_t i, n;
    for (s = in->first; s; s = s->next) {
        end = starts(s->name, "Strings");
        if (end && (!*end || *end == '.'))
            continue;
        for (l = s->first; l; l = l->next) {
            if (!starts(l->raw, "AddReg"))
                continue;
            if (!split(in, l))
                return 0;
            if (!equal(l->key, "AddReg"))
                continue;
            for (i = n = 0; i < l->count; ++i, ++n) {
                for (names = list_names(in, l->fields[i]); (names = strchr(names, ',')) != NULL; ++names)
                    ++n;
            }
            if (n == l->count)
                continue;
            fields = allocate(&in->mem, n * sizeof(*fields));
            if (!fields)
                return 0;
            for (i = n = 0; i < l->count; ++i) {
                names = list_names(in, l->fields[i]);
                if (!strchr(names, ',')) {
                    fields[n++] = l->fields[i];
                    continue;
                }
                for (; names; names = end ? end + 1 : NULL) {
                    end = strchr(names, ',');
                    name = slice(&in->mem, names, end ? (size_t)(end - names) : strlen(names));
                    if (!name)
                        return 0;
                    fields[n++] = trim(name);
                }
            }
            l->fields = fields;
            l->count = n;
        }
    }
    return 1;
}

typedef struct {
    const unsigned char *data;
    size_t size, sections, directory, directories;
    unsigned long headers;
    unsigned count, machine;
    int x64, user;
} Pe;

static const unsigned char *span(const Pe *p, size_t off, size_t size)
{
    return off <= p->size && size <= p->size - off ? p->data + off : NULL;
}

/* PE Format: RVAs are limited to the bytes actually backed by their section. */
static const unsigned char *rva(const Pe *p, unsigned long address,
                                size_t size, size_t *available)
{
    unsigned i;
    unsigned long start, length, raw, delta;
    const unsigned char *s;
    if (address < p->headers && p->headers <= p->size) {
        if (available)
            *available = p->headers - address;
        return size <= p->headers - address ? span(p, address, size) : NULL;
    }
    for (i = 0; i < p->count; ++i) {
        s = p->data + p->sections + 40 * i;
        start = dword(s + 12);
        length = dword(s + 16);
        raw = dword(s + 20);
        if (address < start)
            continue;
        delta = address - start;
        if (delta >= length || size > length - delta || !span(p, raw, length))
            continue;
        if (available)
            *available = length - delta;
        return p->data + raw + delta;
    }
    return NULL;
}

static const char *pe_string(const Pe *p, unsigned long address)
{
    size_t n;
    const unsigned char *s = rva(p, address, 1, &n);
    return s && memchr(s, 0, n) ? (const char *)s : NULL;
}

static int pe_open(Pe *p, const unsigned char *data, size_t size)
{
    const unsigned char *sig, *opt;
    size_t at, fixed, length;
    unsigned magic;
    p->data = data;
    p->size = size;
    if (size < 64 || data[0] != 'M' || data[1] != 'Z')
        return 0;
    at = dword(data + 60);
    sig = span(p, at, 24);
    if (!sig || memcmp(sig, "PE\0\0", 4))
        return 0;
    length = word(sig + 20);
    opt = span(p, at + 24, length);
    if (!opt || length < 96)
        return 0;
    magic = word(opt);
    if (magic != 0x10b && magic != 0x20b)
        return 0;
    p->x64 = magic == 0x20b;
    fixed = p->x64 ? 112 : 96;
    if (length < fixed)
        return 0;
    p->machine = word(sig + 4);
    p->count = word(sig + 6);
    p->headers = dword(opt + 60);
    p->user = word(opt + 68) == 2 || word(opt + 68) == 3;    /* IMAGE_SUBSYSTEM_WINDOWS_GUI, _CUI */
    p->directory = at + 24 + fixed;
    p->directories = dword(opt + fixed - 4);
    if (p->directories > (length - fixed) / 8)
        p->directories = (length - fixed) / 8;
    p->sections = at + 24 + length;
    return span(p, p->sections, p->count * 40UL) != NULL;
}

static unsigned long directory(const Pe *p, unsigned index, unsigned long *size)
{
    const unsigned char *s;
    *size = 0;
    if (index >= p->directories)
        return 0;
    s = p->data + p->directory + index * 8;
    *size = dword(s + 4);
    return dword(s);
}

/* Whether the image imports from the kernel, the HAL or NDIS: a kernel
 * driver, whatever subsystem its header names. */
static int pe_kernel(const Pe *p)
{
    unsigned long size, address = directory(p, 1, &size);
    size_t available = 0;
    const unsigned char *d = address ? rva(p, address, 20, &available) : NULL;
    if (size && size < available)
        available = size;
    for (; available >= 20 && dword(d + 12); d += 20, available -= 20) {
        const char *module = pe_string(p, dword(d + 12));
        if (module && (equal(module, "ntoskrnl.exe") || equal(module, "hal.dll") || equal(module, "ndis.sys")))
            return 1;
    }
    return 0;
}

static int pe_export(const Pe *p, const char *name)
{
    unsigned long address, size, functions, names, ord, count, named;
    const unsigned char *dir, *nt, *ot, *ft;
    const char *item;
    unsigned long i;
    address = directory(p, 0, &size);
    if (!address)
        return 0;
    dir = rva(p, address, 40, NULL);
    if (!dir || size < 40)
        return -1;
    count = dword(dir + 20);
    named = dword(dir + 24);
    functions = dword(dir + 28);
    names = dword(dir + 32);
    ord = dword(dir + 36);
    if (count > p->size / 4 || named > p->size / 4)
        return -1;
    ft = rva(p, functions, count * 4, NULL);
    if (!ft)
        return -1;
    if (*name == '#') {
        i = strtoul(name + 1, NULL, 10);
        if (i < dword(dir + 16))
            return 0;
        i -= dword(dir + 16);
        return i < count && dword(ft + 4 * i) != 0;
    }
    if (!named)
        return 0;
    nt = rva(p, names, named * 4, NULL);
    ot = rva(p, ord, named * 2, NULL);
    if (!nt || !ot)
        return -1;
    for (i = 0; i < named; ++i) {
        item = pe_string(p, dword(nt + 4 * i));
        if (item && !strcmp(item, name)) {
            unsigned slot_number = word(ot + 2 * i);
            return slot_number < count && dword(ft + 4 * slot_number) != 0;
        }
    }
    return 0;
}

static const char *const option_text[] = {
    "approximate WDM 1.20", "WDM 6.00 level", "conditional on the system build",
    "WinWDM class module"
};
static const char option_codes[] = "OVCK";

static const InfConvCatalog default_catalog = {
    InfNameModules, COUNT(InfNameModules), InfNameRows, COUNT(InfNameRows)
};

static char classify(Run *r, const char *module, const char *name)
{
    const InfConvCatalog *c = r->io->catalog ? r->io->catalog : &default_catalog;
    size_t lo = 0, hi = c->module_count, id, mid;
    int cmp, live = -1;
    char code = '-';
    File *f = get(&r->modules, module);
    Pe p;
    r->source = 0;
    if (f) {
        r->source = 2;
        if (!pe_open(&p, f->data, f->size) || p.x64 != r->x64)
            return '-';
        cmp = pe_export(&p, name);
        return cmp == 1 ? 'N' : cmp == 0 ? 'M' : '-';
    }
    if (r->running && InfConvTargets[r->os].nt && r->io->exports) {
        live = r->io->exports(r->io->context, module, name);
        r->source = live >= 0;
        if (live > 0)
            return 'N';
    }
    if (*name == '#' || r->profile < 0)
        return live == 0 ? 'M' : '-';
    while (lo < hi) {
        mid = lo + (hi - lo) / 2;
        if (compare(c->modules[mid].name, module) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == c->module_count || !equal(c->modules[lo].name, module))
        return live == 0 ? 'M' : '-';
    id = lo;
    lo = 0;
    hi = c->name_count;
    while (lo < hi) {
        mid = lo + (hi - lo) / 2;
        cmp = c->names[mid].module == id ? strcmp(c->names[mid].name, name) :
              c->names[mid].module < id ? -1 : 1;
        if (cmp < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < c->name_count && c->names[lo].module == id &&
        !strcmp(c->names[lo].name, name))
        code = c->names[lo].profiles[r->profile];
    if (code == 'N' && live == 0)
        code = 'M';
    if (code == '-' && (live == 0 || (c->modules[id].profiles & (1U << r->profile))))
        code = 'M';
    return code;
}

static void report_only(Run *r, const char *prefix, const char *detail)
{
    add(&r->report, prefix);
    ascii(&r->report, detail);
    add(&r->report, "\r\n");
}

/* user: the image is a program or a user-mode DLL, whose modules the tables
 * do not hold: what is not known there is not missing. */
static void import_name(Run *r, const File *image, int user, const char *module, const char *name)
{
    char *key, *p;
    const char *reported;
    char class_prefix[2] = {0, 0};
    const char *option, *where, *requirement;
    size_t i;
    char code;
    r->source = 0;
    if (equal(module, "wdfldr.sys")) {
        module = "wdfldr.sys";
        name = "KMDF";
        code = r->os <= NT4 || (r->os >= XP && r->os < VISTA) ? 'W' :
               r->os < XP ? 'M' : 'N';
    } else {
        code = classify(r, module, name);
    }
    key = join(&r->mem, module, "!", name);
    if (!key)
        return;
    for (p = key; *p && *p != '!'; ++p)
        *p = (char)lower((unsigned char)*p);
    option = strchr(option_codes, code);
    requirement = option ? option_text[option - option_codes] : "";
    if (code == 'C' && r->os == W95)
        for (i = 0; i < COUNT(InfWin95Conditions); ++i)
            if (!strcmp(name, InfWin95Conditions[i].name)) {
                requirement = InfWin95Conditions[i].condition;
                break;
            }
    /* The host's names that need both (design record 0218). */
    if (code == 'C' && r->os <= NT4 && (!strcmp(name, "CmKeyObjectType") ||
        !strcmp(name, "KeSaveExtendedProcessorState") || !strcmp(name, "KeRestoreExtendedProcessorState")))
        requirement = "WDM 6.00 level and a system build that the host knows";
    where = code == 'M' ? "missing" : code == '-' ? "not checked" :
            code == 'W' ? "WinWDM by default" :
            code == 'C' ? "WinWDM, " :
            option ? "WinWDM with the " :
            r->source == 2 ? "the package" :
            r->source == 1 ? "native, the running system's export table" :
            "native, the target's table";
    logv(r, "import", image->path, " ", key, " ", where,
         requirement,
         (char *)NULL);
    /* The same import can have different providers in different images. */
    class_prefix[0] = user && code == '-' ? 'u' : code;
    reported = join(&r->mem, class_prefix, "", key);
    if (!reported || get(&r->imports, reported))
        return;
    if (!put(&r->mem, &r->imports, reported, key))
        return;
    /* W23 on 9x: an import of a file the package renamed is not changed. */
    if (!InfConvTargets[r->os].nt && get(&r->short83, module) &&
        !equal(get(&r->short83, module), module))
        note(r, 1, "W23 an image imports a renamed file and is not changed: ", key);
    if (code == 'M' || code == '-') {
        if (code == 'M' || !user) {
            ascii(&r->missing, key);
            add(&r->missing, "\r\n");
        }
        report_only(r, code == 'M' ? "I8 missing: " : "I8 not checked: ", key);
    } else if (option) {
        add(&r->report, "I8 WinWDM option: ");
        ascii(&r->report, key);
        add(&r->report, " | ");
        line(&r->report, requirement);
        note(r, 1, "I8 WinWDM option required: ", key);
    } else {
        report_only(r, code == 'N' ? "I2 native: " : "I2 WinWDM: ", key);
    }
}

static const char *basename_of(const char *s);

typedef int (*ImportVisitor)(void *, const char *, const char *, unsigned);

static int pe_imports_compatible(const Pe *p, ImportVisitor visit, void *context)
{
    unsigned long address, size, thunk, entry, high, module_rva;
    const unsigned char *d, *t;
    const char *module, *name;
    size_t n, at, width = p->x64 ? 8 : 4, available;
    unsigned ordinal;
    address = directory(p, 1, &size);
    if (!address)
        return 1;
    d = rva(p, address, 20, &available);
    if (!d)
        return 0;
    if (size && size < available)
        available = size;
    for (at = 0; at + 20 <= available; at += 20, d += 20) {
        thunk = dword(d);
        module_rva = dword(d + 12);
        if (!thunk && !dword(d + 4) && !dword(d + 8) && !module_rva && !dword(d + 16))
            return 1;
        module = pe_string(p, module_rva);
        if (!thunk)
            thunk = dword(d + 16);
        t = thunk ? rva(p, thunk, width, &n) : NULL;
        if (!module || !*module || !t)
            return 0;
        while (n >= width) {
            entry = dword(t);
            high = p->x64 ? dword(t + 4) : entry;
            if (!entry && (!p->x64 || !high))
                break;
            ordinal = 0;
            if (high & 0x80000000UL) {
                ordinal = (unsigned)(entry & 0xffff);
                name = NULL;
            } else {
                name = entry <= 0xfffffffdUL && (!p->x64 || !high) ?
                       pe_string(p, entry + 2) : NULL;
                if (!name || !*name)
                    return 0;
            }
            if (!visit(context, basename_of(module), name, ordinal))
                return 0;
            n -= width;
            t += width;
        }
        if (n < width)
            return 0;
    }
    return 0;
}

typedef struct {
    Run *run;
    const File *image;
    int user;
} ImportReport;

static int report_import(void *context, const char *module, const char *name, unsigned ordinal)
{
    ImportReport *report = context;
    char ordinal_name[8];
    if (equal(module, "wdfldr.sys"))
        report->run->plan_kmdf = 1;
    if (!name) {
        sprintf(ordinal_name, "#%u", ordinal);
        name = ordinal_name;
    }
    import_name(report->run, report->image, report->user, module, name);
    return 1;
}

static int pe_imports(Run *r, const Pe *p, const File *image)
{
    ImportReport report;
    report.run = r;
    report.image = image;
    report.user = p->user && image->image != 1 && !ends(image->path, ".sys") && !pe_kernel(p);
    return pe_imports_compatible(p, report_import, &report);
    return 1;
}

static int separator(char c)
{
    return c == '/' || c == '\\';
}

static const char *basename_of(const char *s)
{
    const char *base = s;
    for (; *s; ++s)
        if (separator(*s))
            base = s + 1;
    return base;
}

static int safe_relative(const char *p)
{
    const char *s, *stem_end;
    if (separator(*p))
        return 0;
    while (*p) {
        s = p;
        while (*p && !separator(*p)) {
            if (strchr(":*?<>|\"", *p) ||
                (unsigned char)*p < 32)
                return 0;
            ++p;
        }
        if (p == s || ((p[-1] == '.' || p[-1] == ' ') &&
            !(p - s == 1 && *s == '.')))
            return 0;
        stem_end = s;
        while (stem_end < p && *stem_end != '.')
            ++stem_end;
        while (stem_end > s && stem_end[-1] == ' ')
            --stem_end;
        if (stem_end - s == 3 &&
            (starts(s, "CON") || starts(s, "NUL") || starts(s, "AUX") || starts(s, "PRN")))
            return 0;
        if (stem_end - s == 4 && (starts(s, "COM") || starts(s, "LPT")) &&
            s[3] >= '1' && s[3] <= '9')
            return 0;
        if (*p)
            ++p;
    }
    return 1;
}

static char *relative(Arena *mem, const char *a, const char *b, const char *c)
{
    const char *parts[3];
    const char *s, *begin;
    char *p, *out;
    size_t i;
    parts[0] = a;
    parts[1] = b;
    parts[2] = c;
    if (!*c || !safe_relative(a) || !safe_relative(b) || !safe_relative(c))
        return NULL;
    p = out = allocate(mem, strlen(a) + strlen(b) + strlen(c) + 3);
    if (!out)
        return NULL;
    for (i = 0; i < 3; ++i) {
        s = parts[i];
        while (*s) {
            begin = s;
            while (*s && !separator(*s))
                ++s;
            if (s - begin != 1 || *begin != '.') {
                if (p != out)
                    *p++ = '/';
                memcpy(p, begin, (size_t)(s - begin));
                p += s - begin;
            }
            if (*s)
                ++s;
        }
    }
    *p = 0;
    return *out ? out : NULL;
}

static int within(const char *base, const char *path)
{
    const char *start = base;
    while (*base && (separator(*base) ? separator(*path) :
                     lower((unsigned char)*base) == lower((unsigned char)*path))) {
        ++base;
        ++path;
    }
    return !*base && (!*path || separator(*path) ||
                     (base > start && separator(base[-1])));
}

static const char *media_path(Inf *in, const char *diskpath, const char *subdir, const char *leaf)
{
    const char *rel;
    const unsigned char *p;
    Buffer converted = {0};
    int loss;
    /* The SourceDisksNames path is relative to the source disk root.
     * relative() rejects a second leading separator, drives and traversal. */
    if (separator(*diskpath))
        ++diskpath;
    rel = relative(&in->mem, diskpath, subdir, leaf);
    p = (const unsigned char *)rel;
    if (!rel || !in->encoding)
        return rel;
    while (*p && *p < 0x80)
        ++p;
    if (!*p)
        return rel;
    /* W17: the ASCII form would write this name differently in the INF
     * (directly or through [Strings]) from the file the package holds, so
     * the INF would name a file that is not there. Renaming the copied
     * file instead would break the vendor's catalog and any name the
     * driver itself opens; the conversion is refused and says why. A probe
     * (S3) only reads, and the conversion meets the name again if used. */
    if (!in->run->unicode && !in->probe) {
        if (!in->run->refusal) {
            Buffer b = {0};
            add(&b, "W17 the plain ASCII form would change the name ");
            ascii(&b, rel);
            add(&b, " that the package copies; rename the file or folder, or on "
                "Windows 2000 and later use /unicode.\r\n");
            in->run->refusal = b.failed ? "W17 the plain ASCII form would change "
                "a file name that the package copies.\r\n" :
                slice(&in->run->mem, b.s, b.n);
            free(b.s);
        }
        return NULL;
    }
    if (!ansi_text(in, &converted, rel, &loss) || loss || !converted.s ||
        !safe_relative(converted.s)) {
        rel = NULL;
    } else {
        rel = slice(&in->mem, converted.s, converted.n);
    }
    free(converted.s);
    return rel;
}

static int read_inside(Run *r, Arena *a, const char *rel,
                       const unsigned char **data, size_t *size)
{
    char *path = join(a, r->input, "/", rel);
    char *real;
    int rc;
    if (!path)
        return -1;
    real = r->io->absolute(r->io->context, path);
    if (!real || !within(r->input, real)) {
        free(real);
        return -1;
    }
    rc = r->io->read(r->io->context, real, data, size);
    free(real);
    return rc;
}

static File *add_file(Run *r, const char *rel, const unsigned char *data,
                      size_t size, int from_io)
{
    File *f = allocate(&r->mem, sizeof(*f));
    if (!f)
        return NULL;
    f->path = slice(&r->mem, rel, strlen(rel));
    if (!f->path || !put(&r->mem, &r->files, f->path, f))
        return NULL;
    f->data = data;
    f->size = size;
    f->from_io = from_io;
    f->told = 0;
    f->image = ends(rel, ".sys") ? 1 : ends(rel, ".dll") ? 2 : 0;
    f->next = NULL;
    *r->last = f;
    r->last = &f->next;
    if (from_io && (ends(rel, ".sys") || ends(rel, ".dll") ||
                    ends(rel, ".exe") || ends(rel, ".vxd")))
        put(&r->mem, &r->modules, basename_of(f->path), f);
    return f;
}

/* A file as MS COMPRESS leaves it is copied and not opened. */
static const char COMPRESSED[] = "I1 compressed file, its functions are not checked; "
    "to have them checked, expand it with EXPAND and convert again: ";
static const char COMPRESSED_VXD[] = "I1 compressed VxD, not opened; whether it runs on Windows 95 is not known: ";

/* Its name says so, and so do its first bytes: EXPAND's two forms. */
static int is_compressed(const File *f)
{
    return ends(f->path, "_") && f->size >= 8 && (!memcmp(f->data, "SZDD\x88\xf0\x27\x33", 8) ||
                                                  !memcmp(f->data, "KWAJ\x88\xf0\x27\xd1", 8));
}

/* F is copied under NAME, a driver's or a DLL's: a compressed one is told
 * once, and one that only has such a name is read as the image it is. */
static File *as_driver(Run *r, File *f, const char *name)
{
    if (f && ends(f->path, "_") && (ends(name, ".sys") || ends(name, ".dll"))) {
        if (!is_compressed(f)) {
            if (f->image != 1)
                f->image = ends(name, ".sys") ? 1 : 2;
            name = slice(&r->mem, name, strlen(name));      /* the map outlives the INF's own memory */
            if (name)
                put(&r->mem, &r->modules, basename_of(name), f);
        } else if (!(f->told & 1)) {
            f->told |= 1;
            note(r, 1, COMPRESSED, f->path);
        }
    }
    return f;
}

static File *copy_file(Inf *in, const char *rel, int compressed, int optional)
{
    Run *r = in->run;
    const unsigned char *data;
    const char *src = rel;
    size_t size, n;
    int rc;
    char *other;
    File *f = get(&r->files, rel);
    if (f)
        return as_driver(r, f, rel);
    rc = read_inside(r, &in->mem, rel, &data, &size);
    if (!rc && compressed && (n = strlen(rel)) != 0) {
        other = slice(&in->mem, rel, n);
        if (!other)
            return NULL;
        other[n - 1] = '_';
        f = get(&r->files, other);
        if (f)
            return as_driver(r, f, rel);
        rc = read_inside(r, &in->mem, other, &data, &size);
        src = other;
    }
    if (rc != 1) {
        if (!optional || rc < 0) {
            logv(r, "file", rel, " -> ", rel, rc < 0 ? " unreadable" : " missing",
                 (char *)NULL);
            note(r, 1, rc < 0 ? "P5 unreadable file: " : "P5 missing file: ", rel);
        }
        return NULL;
    }
    f = add_file(r, src, data, size, 1);
    if (!f) {
        r->io->release(r->io->context, data);
        return NULL;
    }
    return as_driver(r, f, rel);
}

/* W23 on 9x: SETUPX, the 16-bit setup engine of 95, 98 and Me, opens a
 * source file by its 8.3 name only; a long name is never found and Setup
 * asks for the disk (docs/testing/kmdf-9x-readings.md). Use the same
 * 8.3 name for a staged file and every INF reference to it. */
static int dos_char(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '-';
}

/* NAME is a plain 8.3 name: 1 to 8 characters, then optionally a dot and
 * 1 to 3, of letters, digits, '_' and '-' (the characters route B's leaf
 * check and every 9x name reader take). */
static int dos_name(const char *name)
{
    size_t base = 0, ext = 0;
    const char *p = name;
    while (*p && *p != '.' && dos_char((unsigned char)*p))
        ++p, ++base;
    if (!base || base > 8)
        return 0;
    if (!*p)
        return 1;
    if (*p++ != '.')
        return 0;
    while (*p && dos_char((unsigned char)*p))
        ++p, ++ext;
    return !*p && ext >= 1 && ext <= 3;
}

static int short_reserved(const char *name)
{
    static const char *const devices[] = { "CON", "PRN", "AUX", "NUL", "CLOCK$" };
    const char *dot = strchr(name, '.');
    size_t base = dot ? (size_t)(dot - name) : strlen(name), i;
    /* A DOS device name opens the device, whatever the extension. */
    for (i = 0; i < COUNT(devices); ++i)
        if (base == strlen(devices[i]) && starts(name, devices[i]))
            return 1;
    if (base == 4 && (starts(name, "COM") || starts(name, "LPT")) && name[3] >= '1' && name[3] <= '9')
        return 1;
    return 0;
}

static const char *fields83(Inf *in, const Line *l, size_t first, size_t last);

static void take83(Run *r, const char *name)
{
    if (name && *name)
        put(&r->mem, &r->taken83, slice(&r->mem, name, strlen(name)), r);
}

/* The 8.3 name of LEAF on a 9x target (LEAF itself when it is one): its
 * name's first letters and digits, up to eight, and its extension's first
 * three, upper case; a digit or digits at the end of the name while that is
 * taken. The same long name always gets the same 8.3 name in one run. */
static const char *short83(Run *r, const char *leaf)
{
    char base[9], ext[4], name[13], number[12];
    const char *dot, *p, *known;
    size_t nb = 0, ne = 0, keep;
    unsigned long n;
    if (!leaf || !*leaf || InfConvTargets[r->os].nt || dos_name(leaf))
        return leaf;
    known = get(&r->short83, leaf);
    if (known)
        return equal(known, leaf) ? leaf : known;   /* a cabinet member keeps its name */
    dot = strrchr(leaf, '.');
    for (p = leaf; *p && p != dot && nb < 8; ++p)
        if (dos_char((unsigned char)*p))
            base[nb++] = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    for (p = dot ? dot + 1 : ""; *p && ne < 3; ++p)
        if (dos_char((unsigned char)*p))
            ext[ne++] = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    if (!nb)
        base[nb++] = 'F';
    base[nb] = 0;
    ext[ne] = 0;
    for (n = 0; n < 100000000UL; ++n) {
        if (n) {
            sprintf(number, "%lu", n);
            keep = strlen(number) >= 8 ? 0 : 8 - strlen(number);
            if (keep > nb)
                keep = nb;
            sprintf(name, "%.*s%s", (int)keep, base, number);
        } else {
            strcpy(name, base);
        }
        if (ne) {
            strcat(name, ".");
            strcat(name, ext);
        }
        if (!get(&r->taken83, name) && !short_reserved(name))
            break;
    }
    known = slice(&r->mem, name, strlen(name));
    p = slice(&r->mem, leaf, strlen(leaf));
    if (!known || !p || !put(&r->mem, &r->short83, p, (void *)known))
        return leaf;
    take83(r, known);
    note(r, 0, "W23 8.3 name for the 9x setup engine: ", join(&r->mem, p, " -> ", known));
    return known;
}

/* W23 on 9x: a folder of PATH (a package path) that is not an 8.3 name is
 * reported once; the rule renames files, not folders. */
static void folder83(Run *r, const char *path)
{
    const char *p, *start = path;
    char part[260];
    size_t n;
    if (InfConvTargets[r->os].nt || !path)
        return;
    for (p = path; *p; ++p) {
        if (*p != '/' && *p != '\\')
            continue;
        n = (size_t)(p - start);
        if (n && n < sizeof(part)) {
            memcpy(part, start, n);
            part[n] = 0;
            if (!dos_name(part) && !get(&r->folders83, part)) {
                put(&r->mem, &r->folders83, slice(&r->mem, part, n), r);
                note(r, 1, "W23 folder name on a 9x source path is not an 8.3 name and is not changed: ", part);
            }
        }
        start = p + 1;
    }
}

/* The package file F, read for an INF name with a long leaf, written under
 * the leaf's 8.3 name SHORT in the same folder; a compressed source (last
 * character '_') keeps that form. 0 when another file has that path. */
static int rename83(Inf *in, File *f, const char *short_leaf)
{
    Run *r = in->run;
    const char *old, *leaf, *rel, *path;
    char *name;
    size_t dir, n;
    File *other;
    if (!f || !short_leaf || InfConvTargets[r->os].nt)
        return 1;
    old = f->path;
    leaf = basename_of(old);
    if (dos_name(leaf))
        return 1;
    n = strlen(short_leaf);
    name = slice(&r->mem, short_leaf, n);
    if (!name)
        return 0;
    if (ends(old, "_") && n) {
        /* The compressed form SETUPX looks for: a three-character
         * extension's last character becomes '_', a shorter one takes '_'
         * after it, and a name with none takes "._". */
        const char *dot = strrchr(name, '.');
        if (dot && strlen(dot + 1) == 3)
            name[n - 1] = '_';
        else
            name = join(&r->mem, name, dot ? "" : ".", "_");
        if (!name)
            return 0;
    }
    dir = (size_t)(leaf - old);
    rel = dir ? join(&r->mem, slice(&r->mem, old, dir - 1), "/", name) : name;
    path = rel ? join(&r->mem, r->input, "/", rel) : NULL;
    if (!rel || !path)
        return 0;
    other = get(&r->files, rel);
    if ((other && other != f) || (!other && r->io->exists(r->io->context, path) != 0)) {
        /* The INF already names the 8.3 name: nothing is written. */
        if (!r->refusal)
            r->refusal = join(&r->mem, "W23 8.3 name taken by another file of the package: ",
                              rel, "\r\n");
        return 0;
    }
    if (!put(&r->mem, &r->files, rel, f) || !put(&r->mem, &r->renamed, old, r))
        return 0;
    logv(r, "file", old, " -> ", rel, " (W23 8.3 name)", (char *)NULL);
    f->path = rel;
    return 1;
}

/* The source disk's tag file, looked for where the package looks for it
 * (the disk's folder, then the top of the driver folder): 1 it is present
 * and a cabinet, so the files of that disk come from it; 0 it is present
 * and not a cabinet, or absent; -1 its path is refused. The package copies
 * a tag found; the x64 probe only reads it, so both take the same medium. */
static int tag_cabinet(Inf *in, Line *disk, const char *diskpath, int inspect, const char **shown)
{
    const char *tag = value(in, field(disk, 1)), *path;
    const unsigned char *data;
    size_t size;
    File *media;
    int i, cabinet;
    *shown = tag;
    if (!*tag)
        return 0;
    for (i = 0; i < 2; ++i) {
        if (i && !*diskpath)
            break;
        path = media_path(in, i ? "" : diskpath, "", tag);
        if (!path)
            return i ? 0 : -1;
        *shown = path;
        cabinet = ends(path, ".cab");
        if (inspect) {
            if (read_inside(in->run, &in->mem, path, &data, &size) == 1) {
                cabinet = cabinet || (size >= 4 && !memcmp(data, "MSCF", 4));
                in->run->io->release(in->run->io->context, data);
                return cabinet;
            }
        } else if ((media = copy_file(in, path, 0, 1)) != NULL) {
            return cabinet || (media->size >= 4 && !memcmp(media->data, "MSCF", 4));
        }
    }
    return 0;
}

static int source_file(Inf *in, const char *name, File **selected)
{
    Line *file, *disk = NULL;
    const char *diskpath = "", *subdir = "", *id;
    const char *rel, *tagpath;
    int result;
    File *media;
    const unsigned char *data;
    size_t size;
    Pe pe;
    if (selected)
        *selected = NULL;
    if (!*name)
        return 0;
    media = in->probe ? NULL : get(&in->requested, name);
    if (media) {
        if (selected)
            *selected = media;
        return 1;
    }
    file = lookup(in, in->sources[0], name);
    if (!file)
        file = lookup(in, in->sources[1], name);
    if (file) {
        id = value(in, field(file, 0));
        disk = lookup(in, in->names[0], id);
        if (!disk)
            disk = lookup(in, in->names[1], id);
        subdir = value(in, field(file, 1));
    }
    if (disk)
        diskpath = value(in, field(disk, 3));
    rel = media_path(in, diskpath, subdir, name);
    if (!rel) {
        if (!in->probe && !in->source_test)
            note(in->run, 1, "P3 refused source path: ", name);
        return 0;
    }
    /* A disk whose tag is a cabinet ships the file from the cabinet: the
     * probe cannot read the member, so the image is not checked. A refused
     * tag path leaves the loose file, for the package and the probe. */
    result = disk ? tag_cabinet(in, disk, diskpath, in->probe, &tagpath) : 0;
    if (in->probe) {
        if (result > 0)
            return 0;
        result = read_inside(in->run, &in->mem, rel, &data, &size);
        if (result != 1)
            return 0;
        result = pe_open(&pe, data, size) && pe.x64 && pe.machine == 0x8664;
        in->run->io->release(in->run->io->context, data);
        return result;
    }
    if (result < 0) {
        if (!in->source_test)
            note(in->run, 1, "P3 refused tag path: ", tagpath);
    } else if (result > 0) {
        if (!in->source_test)
            note(in->run, 1, "P3 cabinet images not checked: ", tagpath);
        return 1;
    }
    media = copy_file(in, rel, 1, in->source_test);
    if (media)
        put(&in->mem, &in->requested, name, media);
    if (selected)
        *selected = media;
    return media != NULL;
}


static const char *const siblings[] = {
    ".Services", ".HW", ".CoInstallers", ".Interfaces", ".Wdf", ".LogConfig",
    ".FactDef", ".Components", ".Software", ".Filters"
};

static Section *decorated(Inf *in, const char *base, const char *suffix)
{
    return section(in, join(&in->mem, base, "", suffix));
}

static Section *install_section(Inf *in, const char *base)
{
    Section *s;
    if (!InfConvTargets[in->run->os].nt) {
        s = decorated(in, base, ".Win");
        if (!s)
            s = section(in, base);
        if (s)
            return s;
    }
    s = decorated(in, base, in->run->x64 ? ".NTamd64" : ".NTx86");
    if (!s)
        s = decorated(in, base, ".NT");
    if (!s)
        s = section(in, base);
    return s;
}

static void enqueue(Inf *in, Section *s, int kind)
{
    if (!s)
        return;
    if (kind != OTHER && s->kind != kind &&
        (s->kind == OTHER || kind == ADDREG || kind == COPYLIST)) {
        s->kind = kind;
        /* Already written as another kind (a section reached through Needs
         * first, then named by CopyFiles or AddReg): its lines are written
         * again under the new kind, which collects its files or registry
         * values. It keeps its place in the queue and is marked; the next
         * pass over the queue writes it again. The section being rewritten
         * is never marked, as its flag is not yet set. */
        if (s->rewritten) {
            s->redo = 1;
            in->redo = 1;
        }
    }
    if (!s->used) {
        s->used = 1;
        *in->tail = s;
        in->tail = &s->queued;
    }
}

static int matching_section(Inf *in, const char *name)
{
    const char *p = name, *after;
    while ((p = strchr(p, '.')) != NULL) {
        ++p;
        if ((after = starts(p, "NTamd64")) != NULL && (!*after || *after == '.'))
            return in->run->x64;
        if ((after = starts(p, "NTx86")) != NULL && (!*after || *after == '.'))
            return !in->run->x64;
        if ((after = starts(p, "NTarm")) != NULL ||
            (after = starts(p, "NTia64")) != NULL)
            return 0;
    }
    return 1;
}

static const char *copy_item(Inf *in, const char *raw)
{
    const char *name;
    if (*raw != '@')
        return value(in, raw);
    name = join(&in->mem, "@", "", value(in, raw + 1));
    return name ? name : "";
}

/* Needs nesting the probe follows; deeper is "not checked", not a pass. */
#define PROBE_DEPTH 64

/* S3's image check of the sections an install section leads to: 1 every
 * image reached is PE32+, 0 one is not or cannot be read, -1 the Needs
 * nesting went past PROBE_DEPTH, so some sections were not checked. seen
 * holds the sections entered, active or done: a cycle or a shared section
 * is checked once, and any result other than 1 ends the whole probe, so a
 * section seen again needs no result of its own. */
static int probe_images(Inf *in, Map *seen, Section *s, unsigned depth, int *found)
{
    Line *l, *f;
    Section *target;
    const char *item;
    size_t i;
    int rc;
    if (!s || get(seen, s->name))
        return 1;
    if (depth == PROBE_DEPTH)
        return -1;
    if (!put(&in->mem, seen, s->name, s))
        return 0;
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 0;
        if (equal(l->key, "CopyFiles")) {
            for (i = 0; i < l->count; ++i) {
                item = copy_item(in, l->fields[i]);
                if (*item == '@') {
                    if (ends(item, ".sys") || ends(item, ".dll")) {
                        *found = 1;
                        if (!source_file(in, item + 1, NULL))
                            return 0;
                    }
                    continue;
                }
                target = section(in, item);
                for (f = target ? target->first : NULL; f; f = f->next) {
                    if (!split(in, f))
                        return 0;
                    item = value(in, *field(f, 1) ? field(f, 1) : field(f, 0));
                    if (ends(item, ".sys") || ends(item, ".dll") ||
                        ends(value(in, field(f, 0)), ".sys") ||
                        ends(value(in, field(f, 0)), ".dll")) {
                        *found = 1;
                        if (!source_file(in, item, NULL))
                            return 0;
                    }
                }
            }
        } else if (equal(l->key, "Needs")) {
            for (i = 0; i < l->count; ++i) {
                rc = probe_images(in, seen, section(in, value(in, l->fields[i])),
                                  depth + 1, found);
                if (rc != 1)
                    return rc;
            }
        }
    }
    return 1;
}

static int generic_x64(Inf *in, Section *models)
{
    Line *l;
    Section *s;
    Map seen;
    int found, ok, rc, any = 0;
    /* One table for every probe, emptied before each: the run's arena does
     * not grow with each install section probed. */
    memset(&seen, 0, sizeof(seen));
    for (l = models->first; l; l = l->next) {
        if (!split(in, l))
            return 0;
        s = install_section(in, value(in, field(l, 0)));
        if (!s)
            continue;
        if (!s->fallback_probe) {
            found = 0;
            if (seen.cap)
                memset(seen.items, 0, seen.cap * sizeof(*seen.items));
            seen.count = 0;
            in->probe = 1;
            rc = probe_images(in, &seen, s, 0, &found);
            in->probe = 0;
            ok = rc == 1 && found;
            if (rc < 0)
                note(in->run, 1, "S3 Needs nested too deep to check the x64 images: ",
                     s->name);
            s->fallback_probe = ok ? 1 : -1;
        }
        if (s->fallback_probe > 0)
            any = 1;
        else
            return 0;
    }
    return any;
}

typedef struct {
    Section *s;
    const char *text;
    unsigned long version[5];
    int platform, has_version;
} Decoration;

static int decoration(Inf *in, const char *base, const char *text, Decoration *d)
{
    const char *p, *dot;
    char *end;
    unsigned i;
    memset(d, 0, sizeof(*d));
    d->text = text;
    p = starts(text, "NT");
    if (!p)
        return 0;
    if ((dot = starts(p, "x86")) != NULL) {
        d->platform = 1;
        p = dot;
    } else if ((dot = starts(p, "amd64")) != NULL) {
        d->platform = 2;
        p = dot;
    }
    for (i = 0; *p == '.' && i < COUNT(d->version); ++i) {
        ++p;
        if (*p == '.' || !*p)
            continue;
        if (*p < '0' || *p > '9')
            return 0;
        d->version[i] = strtoul(p, &end, i == 3 ? 0 : 10);
        if (!i)
            d->has_version = 1;
        p = end;
    }
    if (*p)
        return 0;
    d->s = section(in, join(&in->mem, base, ".", text));
    return 1;
}

static int version_compare(const Decoration *a, const Decoration *b)
{
    unsigned i;
    const unsigned fields[] = {0, 1, 4};
    if (a->has_version != b->has_version)
        return a->has_version - b->has_version;
    for (i = 0; i < COUNT(fields); ++i) {
        unsigned f = fields[i];
        if (a->version[f] != b->version[f])
            return a->version[f] > b->version[f] ? 1 : -1;
    }
    return 0;
}

static int applicable(Run *r, const Decoration *d)
{
    const InfConvTarget *target = &InfConvTargets[r->os];
    unsigned minor = r->x64 ? target->x64_minor : target->minor;
    if (d->version[2] && d->version[2] != (r->os == WS03 ? 3UL : 1UL))
        return 0;
    if (d->version[4] && (r->os != W10 || (r->running && d->version[4] > r->build)))
        return 0;
    return d->version[0] < target->major ||
           (d->version[0] == target->major && d->version[1] <= minor);
}

static int has_models(Inf *in, Section *s)
{
    Line *l;
    if (!s)
        return 0;
    if (!s->has_models) {
        s->has_models = -1;
        for (l = s->first; l && split(in, l); l = l->next) {
            if (*l->key && *field(l, 0)) {
                s->has_models = 1;
                break;
            }
        }
    }
    return s->has_models > 0;
}

static Section *choose(Inf *in, Line *l, const char *base)
{
    Run *r = in->run;
    Decoration d, best = {0}, fallback_arch = {0}, fallback_nt = {0}, chosen = {0};
    Section *plain = section(in, base), *candidate;
    int platform = r->x64 ? 2 : 1, cmp;
    const char *text, *why, *match;
    Buffer seen = {0};
    size_t i;
    if (plain)
        plain->model_declared = 1;
    add(&seen, base);
    add(&seen, !plain ? " (absent)" : has_models(in, plain) ? " (models)" : " (empty)");
    for (i = 1; i < l->count; ++i) {
        text = value(in, l->fields[i]);
        candidate = section(in, join(&in->mem, base, ".", text));
        if (candidate)
            candidate->model_declared = 1;
        add(&seen, ", ");
        add(&seen, base);
        add(&seen, ".");
        add(&seen, text);
        if (!decoration(in, base, text, &d)) {
            add(&seen, " (not a decoration)");
            continue;
        }
        if (d.platform && d.platform != platform) {
            add(&seen, " (other platform)");
            continue;
        }
        add(&seen, !d.s ? " (absent)" : has_models(in, d.s) ? " (models)" : " (empty)");
        if (r->os >= XP && applicable(r, &d)) {
            cmp = version_compare(&d, &best);
            if (!best.text || cmp > 0 || (!cmp && d.platform > best.platform))
                best = d;
        }
        if (!has_models(in, d.s) || (d.version[2] && d.version[2] != (r->os == WS03 ? 3UL : 1UL)) ||
            (r->os == W10 && r->running && d.version[4] > r->build))
            continue;
        if (d.platform) {
            if (!fallback_arch.s || version_compare(&d, &fallback_arch) < 0)
                fallback_arch = d;
        } else if ((!r->x64 || generic_x64(in, d.s)) &&
                   (!fallback_nt.s || version_compare(&d, &fallback_nt) < 0)) {
            fallback_nt = d;
        }
    }
    match = best.text ? (best.s ? best.s->name : "absent section") :
            r->x64 ? "none" : plain ? plain->name : "absent section";
    in->generic = 0;
    if (has_models(in, best.s)) {
        chosen = best;
        why = "S2: the Windows match has model lines";
    } else if (!best.text && !r->x64 && has_models(in, plain)) {
        chosen.s = plain;
        why = "S2: the Windows match, the undecorated section, has model lines";
    } else {
        why = "S3: the Windows match has no model line";
        if (fallback_arch.s) {
            chosen = fallback_arch;
            why = "S3: the lowest-version decoration of the target's platform with model lines";
        } else if (fallback_nt.s) {
            chosen = fallback_nt;
            in->generic = r->x64;
            why = "S3: the lowest-version plain NT decoration with model lines";
        } else if (has_models(in, plain) && (!r->x64 || generic_x64(in, plain))) {
            chosen.s = plain;
            in->generic = r->x64;
            why = "S3: the undecorated section";
        }
        if (chosen.s)
            note(r, 0, "S3 fallback section: ", chosen.s->name);
    }
    logv(r, "models", in->inf, " entry ", l->key, ": considered ",
         seen.failed ? "" : seen.s, (char *)NULL);
    logv(r, "models", in->inf, " entry ", l->key, ": Windows match ", match,
         "; used ", chosen.s ? chosen.s->name : "none", "; ", why, (char *)NULL);
    free(seen.s);
    if (chosen.s) {
        note(r, 0, "S2/S3 models: ", chosen.s->name);
        if (chosen.text)
            note(r, 0, "S3 source decoration: ", chosen.text);
        if (chosen.version[3])
            note(r, 0, "S1 suite mask assumed applicable: ", chosen.text);
    }
    return chosen.s;
}

static const char *with_fields(Inf *in, const char *key, const char *const *fields,
                               size_t n)
{
    Buffer b = {0};
    const char *s;
    size_t i;
    if (*key) {
        add(&b, key);
        add(&b, " = ");
    }
    for (i = 0; i < n; ++i) {
        if (i)
            add(&b, ",");
        add(&b, fields[i]);
    }
    s = b.failed ? NULL : slice(&in->mem, b.s ? b.s : "", b.n);
    free(b.s);
    if (!s)
        in->mem.failed = 1;
    return s;
}

static const char *field_replace(Inf *in, Line *l, size_t index, const char *value_text)
{
    const char **array = allocate(&in->mem, l->count * sizeof(*array));
    if (!array)
        return NULL;
    memcpy(array, l->fields, l->count * sizeof(*array));
    array[index] = value_text;
    return with_fields(in, l->key, array, l->count);
}

/* W19: the longest section name the 9x setup engine reads: the Windows 95
 * DDK's INC16/SETUPX.H sets MAX_SECT_NAME_LEN at 32 with the terminating
 * zero, and 98 SE's SETUPX read a 31-character name and refused 32 and
 * longer (record 0111, section 12). A name is measured as written, in its
 * ASCII form (W17). */
#define SECTION_NAME_9X 31

/* W21: conservative bounds below what 98 SE's and Me's SETUPX were seen to
 * refuse (record 0111, section 12): they read a 63 KB file and not one of
 * 65,535 bytes, and 5,000 short lines and not 8,000 in 48 KB. On Me,
 * INFREAD9 did not return on a probe INF with 1,000 extra sections and did
 * on 700. */
#define INF_BYTES_9X 61440UL
#define INF_LINES_9X 5000UL
#define INF_SECTIONS_ME 700UL

/* W20: the longest item line written for the 9x setup engine, as written
 * and with no line end: conservatively below what 98 SE's and Me's SETUPX
 * were seen to read whole (record 0111, section 12; the Windows 95 DDK's
 * INC16/SETUPX.H has LINE_LEN 256). */
#define INF_LINE_9X 250

/* TEXT as the ASCII form writes it (W17), quotes followed as there, with
 * nothing reported. */
static const char *ascii_name(Inf *in, const char *text)
{
    Buffer b = {0};
    const char *result;
    int quiet = in->quiet;
    in->quiet = 1;
    ascii_form(in, "", &b, text, 0);
    in->quiet = quiet;
    result = b.failed ? NULL : slice(&in->mem, b.s ? b.s : "", b.n);
    free(b.s);
    if (!result)
        in->mem.failed = 1;
    return result;
}

/* TEXT, a name as the converted INF writes it, as SETUPX reads it: spaces
 * and tabs around it dropped, and the quotes of a quoted name taken off
 * ("" inside it is one quote). */
static const char *setupx_name(Inf *in, const char *text)
{
    Buffer b = {0};
    const char *end, *result;
    while (*text == ' ' || *text == '\t')
        ++text;
    end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t'))
        --end;
    if (end - text >= 2 && *text == '"' && end[-1] == '"') {
        for (++text, --end; text < end; ++text) {
            append(&b, text, 1);
            if (*text == '"' && text + 1 < end && text[1] == '"')
                ++text;
        }
    } else {
        append(&b, text, (size_t)(end - text));
    }
    result = b.failed ? NULL : slice(&in->mem, b.s ? b.s : "", b.n);
    free(b.s);
    if (!result)
        in->mem.failed = 1;
    return result;
}

static int reserve(Inf *in, const char *name)
{
    const char *written, *read;
    if (!name || !*name)
        return 1;
    written = ascii_name(in, name);
    read = written ? setupx_name(in, written) : NULL;
    return written && read && put(&in->mem, &in->reserved, written, in) &&
           (!*read || put(&in->mem, &in->reserved, read, in));
}

/* W19: reserve in IN every section's name and written name in FROM, and
 * every key and every field of every line, raw and as its value in FROM,
 * so no name FROM has, names, or keeps unresolved in a directive left as
 * written, and no DestinationDirs key, is given to an added section. */
static int reserve_lines(Inf *in, Inf *from)
{
    Section *t;
    Line *l;
    const char *v;
    size_t i;
    for (t = from->first; t; t = t->next) {
        if (!reserve(in, t->name) || !reserve(in, t->output))
            return 0;
        for (l = t->first; l; l = l->next) {
            if (!split(from, l) || !reserve(in, l->key) || !reserve(in, value(from, l->key)))
                return 0;
            for (i = 0; i < l->count; ++i) {
                v = value(from, l->fields[i]);
                if (!reserve(in, l->fields[i]) || !reserve(in, v) ||
                    (*v == '@' && !reserve(in, v + 1)))
                    return 0;
            }
        }
    }
    return !from->mem.failed;
}

/* W19: the name of a section the conversion adds (W9's loader section
 * and W20's joined sections): DP and 8 hex digits of a hash of the
 * section it serves and its role, letters, digits and _ only, with _2, _3
 * and so on while the name is reserved; reserved in its turn. */
static const char *added_name(Inf *in, const char *base, const char *suffix)
{
    char name[40];
    const char *p, *taken;
    unsigned long i, h = 2166136261UL;
    for (p = base; *p; ++p)
        h = ((h ^ (unsigned char)lower((unsigned char)*p)) * 16777619UL) & 0xffffffffUL;
    for (p = suffix; *p; ++p)
        h = ((h ^ (unsigned char)lower((unsigned char)*p)) * 16777619UL) & 0xffffffffUL;
    sprintf(name, "DP%08lX", h);
    for (i = 2; get(&in->reserved, name); ++i)
        sprintf(name, "DP%08lX_%lu", h, i);
    taken = slice(&in->mem, name, strlen(name));
    if (!taken || !reserve(in, taken))
        return NULL;
    return taken;
}

/* Until settle_9x names the loader section, use a marker outside the
 * ASCII range of written INF lines. */
#define MARK 0xff

static int loader_mark(Inf *in, Section *s)
{
    char mark[24];
    if (!s->output) {
        if (!in->run->refusal)
            in->run->refusal = join(&in->run->mem, "W9 no name for the loader section of ",
                                    s->name, "; nothing is written.\r\n");
        in->mem.failed = 1;  /* never written without its loader section */
        return 0;
    }
    sprintf(mark, "%c%lu%c", MARK, (unsigned long)in->marks++, MARK);
    s->loader = slice(&in->mem, mark, strlen(mark));
    return s->loader != NULL;
}

/* A report line that names a loader section: made once the name is given. */
struct Later {
    struct Later *next;
    const char *rule, *before, *after, *why;
    const Section *s;
    const Line *current;
};

static void later(Inf *in, const char *rule, const Section *s, const char *before,
                  const char *after, const char *why)
{
    struct Later *l = allocate(&in->mem, sizeof(*l));
    if (!l || !after)
        return;
    l->next = NULL;
    l->rule = rule;
    l->s = s;
    l->before = before;
    l->after = after;
    l->why = why;
    l->current = in->current;
    *in->later_last = l;
    in->later_last = &l->next;
}

/* An install section's line that ends with SEP and the loader mark. */
static void out_loader(Inf *in, Section *s, const char *text, const char *sep)
{
    if (!text) {
        s->rewrite.failed = 1;
        return;
    }
    if (in->run->unicode)
        add(&s->rewrite, text);
    else
        ascii_form(in, s->name, &s->rewrite, text, 0);
    add(&s->rewrite, sep);
    add(&s->rewrite, s->loader);
    add(&s->rewrite, "\r\n");
}

static const char *inf_literal(Inf *in, const char *text)
{
    Buffer b = {0};
    const char *p, *result;
    for (p = text; *p && !strchr("\",;%= \t", *p); ++p)
        ;
    if (!*p)
        return text;
    add(&b, "\"");
    for (p = text; *p; ++p) {
        append(&b, p, 1);
        if (*p == '%' || *p == '"')
            append(&b, p, 1);
    }
    add(&b, "\"");
    result = b.failed ? NULL : slice(&in->mem, b.s, b.n);
    if (!result)
        in->mem.failed = 1;
    free(b.s);
    return result;
}

/* W9 adds a loader section because 9x does not process .Services. */
static int w9_loader(Inf *in, Section *s, const char *reg_name, Buffer *out)
{
    Run *r = in->run;
    const char *entry, *image;
    Section section_reg, *reg = &section_reg;
    const char *rule = r->os == W95 ? "W9a" : "W9";
    int ok;
    in->current = NULL;
    memset(reg, 0, sizeof(*reg));
    reg->name = reg->output = reg_name;
    reg->last = &reg->first;
    image = inf_literal(in, s->w9_image);
    if (!image)
        return 0;
    entry = r->os == W95 ? "HKR,,DevLoader,,*WDMKIT" : "HKR,,DevLoader,,*ntkern";
    out_line(in, reg, entry);
    change(in, rule, reg, NULL, entry, "9x loader");
    entry = join(&in->mem, "HKR,,NTMPDriver,,", "", image);
    out_line(in, reg, entry);
    change(in, rule, reg, NULL, entry, "driver image");
    add(out, "\r\n[");
    add(out, reg_name);
    line(out, "]");
    if (reg->rewrite.n)
        append(out, reg->rewrite.s, reg->rewrite.n);
    ok = !reg->rewrite.failed && !out->failed;
    free(reg->rewrite.s);
    return ok;
}

/* PATH as a command line takes it: quoted when it holds anything but
 * letters, digits and the signs that mean nothing to the command
 * processor. */
static const char *quoted_path(Inf *in, const char *path)
{
    const char *p;
    for (p = path; p && *p; ++p)
        if (!(*p >= '0' && *p <= '9') && !(lower((unsigned char)*p) >= 'a' && lower((unsigned char)*p) <= 'z') &&
            !strchr("._-\\:~$", *p))
            return join(&in->mem, "\"", path, "\"");
    return path;
}

/* W16: the step that hosts IMAGE as SERVICE on NT 3.1 to 4.0; ORIGIN is the
 * package's file it comes from. */
static void one_driver(Inf *in, const char *service, const char *origin, const char *image)
{
    Run *r = in->run;
    Hosted *h;
    int more = in->hosted != NULL, taken = 0;
    for (h = in->hosted; h; h = h->next) {
        if (equal(h->name, basename_of(image)) && !equal(h->origin, origin))
            taken = 1;
        else if (equal(h->name, basename_of(image)) && equal(h->service, service))
            more = 0;
    }
    /* HOSTCTL registers one image, under one name, for every hardware ID of
     * its INF. */
    if (more)
        note(r, 1, "W16 this INF names more than one driver; convert each device alone (/device), "
             "since HOSTCTL gives a driver every hardware ID of its INF: ", basename_of(origin));
    /* Nor can one system hold two drivers of one name. */
    if (taken)
        note(r, 1, "W16 two files of this package are drivers of one name; Windows NT can host only one of them: ",
             basename_of(origin));
    h = allocate(&in->mem, sizeof(*h));
    if (!h)
        return;
    h->origin = origin;
    h->name = basename_of(image);
    h->service = service;
    h->next = in->hosted;
    in->hosted = h;
}

static void hosted_step(Inf *in, const char *service, const char *origin, const char *image)
{
    Run *r = in->run;
    const char *command = join(&in->mem, "HOSTCTL install", " ", quoted_path(in, service));
    one_driver(in, service, origin, image);
    image = quoted_path(in, image);
    if (command)
        command = join(&in->mem, command, " ", image);
    if (command)
        command = join(&in->mem, command, " /inf ", quoted_path(in, in->inf));
    /* Every install section of one INF names the same service and image:
     * the steps are given once per INF, not once per section. */
    if (command && r->report.s && r->report.n && strstr(r->report.s, command))
        return;
    note(r, 0, "W16 ", command);
    if (command && (strchr(command, '%') || strchr(origin, '%')))
        note(r, 1, "W16 the command processor changes a name with a percent sign; "
             "rename the file, and the INF's lines that name it, first: ", command + 16);
}

/* The step for the image (a leaf name) the package holds as SOURCE. HOSTCTL
 * copies the file it is given under that file's own name: one the package
 * holds compressed (NAME.SY_) or under another name is first put beside the
 * INF as the copy list would name it, or in a folder of its own where the
 * package has another file of that name. */
static void hosted_file_step(Inf *in, const char *service, const char *source, const char *image)
{
    const char *given = source;
    const unsigned char *data;
    size_t size;
    char folder[24] = "HOSTED";
    unsigned n = 0;
    if (in->source_cabinet)
        note(in->run, 1, "W16 the driver is in a cabinet; extract it into the converted folder first: ", source);
    if (!equal(basename_of(source), image)) {
        given = image;
        if (read_inside(in->run, &in->mem, image, &data, &size) == 1) {
            in->run->io->release(in->run->io->context, data);
            /* Neither a file nor a folder with that file in it. */
            while (read_inside(in->run, &in->mem, folder, &data, &size) == 1 ||
                   read_inside(in->run, &in->mem, join(&in->mem, folder, "/", image), &data, &size) == 1) {
                in->run->io->release(in->run->io->context, data);
                sprintf(folder, "HOSTED%u", ++n);
            }
            given = join(&in->mem, folder, "\\", image);
            note(in->run, 0, "W16 MD ", slice(&in->mem, folder, strlen(folder)));
        }
        note(in->run, 0, "W16 ", join(&in->mem, ends(source, "_") ? "EXPAND " : "COPY ", quoted_path(in, source),
                                         join(&in->mem, " ", "", quoted_path(in, given))));
    }
    hosted_step(in, service, source, given);
}

static const char *package_source(Inf *in, Section *s, const char *file);
static int reserve_lines(Inf *in, Inf *from);

/* The line by which the lists of HW, an install or .HW section, give the
 * device's own key the value NAME; NULL for none. A line that takes a value
 * back (0x4), makes the key alone (0x10) or only replaces a value that is
 * there (0x20) gives none, and one that yields (0x2) no more than was given.
 * HOSTCTL reads the first 64 lists of a line. */
static Line *key_line(Inf *in, Section *hw, const char *name)
{
    Line *a, *l, *given = NULL;
    Section *reg;
    const char *list;
    size_t i;
    unsigned long flags;
    for (a = hw ? hw->first : NULL; a; a = a->next) {
        if (!split(in, a))
            return a;
        if (!equal(a->key, "AddReg"))
            continue;
        for (i = 0; i < a->count && i < 64; ++i) {
            list = value(in, field(a, i));
            reg = matching_section(in, list) ? section(in, list) : NULL;
            for (l = reg ? reg->first : NULL; l; l = l->next) {
                if (!split(in, l))
                    return l;
                if (!equal(value(in, field(l, 0)), "HKR") || *value(in, field(l, 1)) || !equal(value(in, field(l, 2)), name))
                    continue;
                flags = strtoul(value(in, field(l, 3)), NULL, 0);
                if (flags & 4)
                    given = NULL;
                else if (!(flags & 0x10) && (flags & 0x20 ? given != NULL : !given || !(flags & 2)))
                    given = l;
            }
        }
    }
    return given;
}

/* Whether the N bytes at DATA hold TEXT, plain ASCII, as UTF-16. */
static int holds_wide(const unsigned char *data, size_t n, const char *text)
{
    size_t i, j, length = strlen(text);
    if (n < 2 * length)
        return 0;
    for (i = 0; i <= n - 2 * length; ++i) {
        for (j = 0; j < length && data[i + 2 * j] == (unsigned char)text[j] && !data[i + 2 * j + 1]; ++j)
            ;
        if (j == length)
            return 1;
    }
    return 0;
}

static Line *added_line(Inf *in, Section *s, const char *text)
{
    Line *l = text ? allocate(&in->mem, sizeof(*l)) : NULL;
    if (!l)
        return NULL;
    memset(l, 0, sizeof(*l));
    l->raw = text;
    *s->last = l;
    s->last = &l->next;
    return l;
}

/* W30: LINE_TEXT in a list of its own that the .HW section of the install
 * section S names, after all that it has: in its last AddReg line, or in a
 * new one; what is missing is made. */
static void hardware_line(Inf *in, Section *s, const char *role, const char *line_text, const char *why)
{
    Section *hw, *reg;
    Line *l, *add = NULL;
    const char *name, **fields;
    if (!in->reserved_ready) {
        if (!reserve_lines(in, in))
            return;
        in->reserved_ready = 1;
    }
    name = added_name(in, s->name, role);
    reg = name ? new_section(in, name) : NULL;
    name = join(&in->mem, s->name, "", ".HW");
    hw = name ? new_section(in, name) : NULL;
    if (!reg || !hw || !added_line(in, reg, line_text))
        return;
    for (l = hw->first; l; l = l->next) {
        if (!split(in, l))
            return;
        if (!equal(l->key, "AddReg"))
            continue;
        add = l;
    }
    l = add;
    if (l && l->count < 64) {       /* as many as HOSTCTL reads */
        fields = l->fields ? allocate(&in->mem, (l->count + 1) * sizeof(*fields)) : NULL;
        if (!fields)
            return;
        memcpy((void *)fields, l->fields, l->count * sizeof(*fields));
        fields[l->count] = reg->name;
        l->raw = with_fields(in, l->key, fields, l->count + 1);
        l->fields = NULL;
        if (!l->raw)
            return;
    } else if (!added_line(in, hw, join(&in->mem, "AddReg=", "", reg->name)))
        return;
    in->current = NULL;
    change(in, "W30", hw, NULL, line_text, why);
}

/* W30 on NT 3.1 to 4.0: what Windows 2000 does itself for a serial port when
 * it installs one, for the driver SOURCE of the install section S.  Windows'
 * class installer names the port; the driver host chooses the name on the
 * computer (record 0216).  The class holds printer ports too, which get none:
 * those whose INF or driver says so.  FTDI's bus driver makes its port only on Windows
 * 2000 and later, or where its ConfigData has bit 2; 0x10 is its own default
 * for the rest. */
static void serial_nt(Inf *in, Section *s, const char *source)
{
    Section *version = section(in, "Version"), *hw = decorated(in, s->name, ".HW");
    const unsigned char *data;
    size_t size;
    Line *l = lookup(in, version, "Class"), *guid = lookup(in, version, "ClassGuid");
    int port = (l && equal(value(in, field(l, 0)), "Ports")) ||
               (guid && equal(value(in, field(guid, 0)), "{4D36E978-E325-11CE-BFC1-08002BE10318}"));
    int bus = equal(basename_of(source), "ftdibus.sys");
    if (port && (l = key_line(in, s, "PortSubClass")) != NULL &&
        (l->count < 5 || !strtoul(value(in, field(l, 4)), NULL, 16)))
        port = 0;
    if ((!port && !bus) || read_inside(in->run, &in->mem, source, &data, &size) != 1)
        return;
    if (port && holds_wide(data, size, "PortName") && !holds_wide(data, size, "LPT") &&
        !holds_wide(data, size, "\\Device\\Parallel") && !key_line(in, hw, "PortName"))
        hardware_line(in, s, ".INFCONV.Port", "HKR,,PortName,0x00000002,\"COM*\"",
                      "the driver host gives the port a free COM name");
    if (bus && holds_wide(data, size, "FTDIBUS\\COMPORT&VID_") && !key_line(in, hw, "ConfigData"))
        hardware_line(in, s, ".INFCONV.Bus", "HKR,,ConfigData,0x00010001,0x14",
                      "the driver makes its serial port, as on Windows 2000");
    in->run->io->release(in->run->io->context, data);
}

static void service_info(Inf *in, Section *s, Section *services)
{
    Line *l, *b, *binary = NULL;
    const char *service, *image, *source;
    int primary = 0, is_primary;
    Section *install;
    Run *r = in->run;
    for (l = services->first; l; l = l->next) {
        if (!split(in, l))
            return;
        if (!equal(l->key, "AddService"))
            continue;
        install = section(in, value(in, field(l, 2)));
        b = lookup(in, install, "ServiceBinary");
        is_primary = (strtoul(value(in, field(l, 1)), NULL, 0) & 2) != 0;
        if (!b)
            continue;
        if (!binary || (!primary && is_primary)) {
            binary = b;
            service = value(in, field(l, 0));
            primary = is_primary;
            if (primary)
                break;
        }
    }
    if (!binary)
        return;
    image = basename_of(value(in, field(binary, 0)));
    if (!*image)
        return;
    s->serviced = 1;
    s->plan_service = service;
    s->plan_image = image;
    if (!InfConvTargets[r->os].nt)
        /* W23: the image as the converted copy list names it. */
        s->w9_image = short83(r, image);
    else if (r->os <= NT4) {
        source = package_source(in, s, value(in, field(binary, 0)));
        s->plan_source = source;
        s->plan_cabinet = in->source_cabinet;
        if (source) {
            hosted_file_step(in, service, source, image);
            serial_nt(in, s, source);
        } else {
            hosted_step(in, service, image, image);
        }
    }
}

static int sibling_drop(Run *r, size_t index)
{
    if (r->os < W10 && index >= 7)
        return 13;
    if (!InfConvTargets[r->os].nt && index <= 4)
        return 8;
    if (r->os < VISTA && index == 4)
        return 14;
    return 0;
}

static const char *first_image(Inf *in, const char *data);
static int wdmaud_key(const char *subkey);

/* Whether a DevLoader value names only Windows 98's own loaders: *ntkern
 * and MMDEVLDR, alone or in a list. */
static int loader_98(Inf *in, const char *loader)
{
    char *list = slice(&in->mem, loader, strlen(loader)), *item, *comma;
    if (!list) {
        in->mem.failed = 1;
        return 0;
    }
    for (item = list; item; item = comma) {
        comma = strchr(item, ',');
        if (comma)
            *comma++ = 0;
        item = trim(item);
        if (!equal(item, "*ntkern") && !equal(item, "mmdevldr.vxd"))
            return 0;
    }
    return 1;
}

/* An AlsoInstall entry's section when it is one of this INF's: a bare
 * name, or one qualified with this INF's own file name; NULL otherwise. */
static const char *also_install_local(Inf *in, const char *entry)
{
    char *name = slice(&in->mem, entry, strlen(entry)), *paren, *close;
    if (!name) {
        in->mem.failed = 1;
        return NULL;
    }
    paren = strchr(name, '(');
    if (paren) {
        close = strchr(paren, ')');
        if (close)
            *close = 0;
        if (!equal(trim(paren + 1), in->inf))
            return NULL;
        *paren = 0;
    }
    name = trim(name);
    return *name ? name : NULL;
}

/* An AddReg row's flags, decimal or 0x hexadecimal: 0 when the field is not
 * one number of at most 32 bits, whatever the host's integer width. */
static int addreg_flags(Inf *in, Line *l, unsigned long *flags)
{
    const char *p = value(in, field(l, 3));
    unsigned base = 10, digit;
    unsigned long n = 0;
    *flags = 0;
    if (!*p)
        return 1;
    if (starts(p, "0x")) {
        base = 16;
        p += 2;
        if (!*p)
            return 0;
    }
    for (; *p; ++p) {
        int c = lower((unsigned char)*p);
        if (c >= '0' && c <= '9')
            digit = (unsigned)(c - '0');
        else if (base == 16 && c >= 'a' && c <= 'f')
            digit = (unsigned)(c - 'a' + 10);
        else
            return 0;
        if (n > (0xffffffffUL - digit) / base)
            return 0;
        n = n * base + digit;
    }
    *flags = n;
    return 1;
}

/* REG_SZ, or REG_EXPAND_SZ with 0x00020000. */
static int string_flags(unsigned long flags)
{
    return (flags & 0xffff0001UL) == 0 || (flags & 0xffff0001UL) == 0x00020000UL;
}

/* W9b: the HKR values one AddReg section leaves on the device's software
 * key, in order: the last write standing, a no-clobber write only where none
 * stands, an overwrite-only write only where one stands, a deletion clearing
 * it, and a key-only row writing none (FLG_ADDREG_NOCLOBBER 2,
 * FLG_ADDREG_DELVAL 4, FLG_ADDREG_KEYONLY 10h, FLG_ADDREG_OVERWRITEONLY 20h,
 * FLG_ADDREG_KEYONLY_COMMON 2000h, as SETUPAPI.H spells them); and whether it
 * registers a WinMM driver other than WDMAUD.DRV. */
static int scan_addreg_95(Inf *in, Section *reg, const char **data, const char **loader, int *native)
{
    Line *l;
    const char *subkey, *name, *written, **slot;
    unsigned long flags;
    int valid;
    for (l = reg ? reg->first : NULL; l; l = l->next) {
        if (!split(in, l))
            return 0;
        if (l->count < 3 || !equal(value(in, field(l, 0)), "HKR"))
            continue;
        subkey = value(in, field(l, 1));
        name = value(in, field(l, 2));
        if (starts(subkey, "Drivers\\") && strchr(subkey + 8, '\\') && !wdmaud_key(subkey))
            *native = 1;
        if (*subkey || (!equal(name, "DevLoader") && !equal(name, "NTMPDriver")))
            continue;
        /* A flags field that is no number names no image. */
        valid = addreg_flags(in, l, &flags);
        if (flags & (0x10 | 0x2000))
            continue;
        slot = equal(name, "DevLoader") ? loader : data;
        /* Only string data names a loader or an image; other data writes
         * an empty one. */
        written = valid && l->count >= 5 && string_flags(flags) ? value(in, field(l, 4)) : "";
        if (flags & 4)
            *slot = NULL;
        else if ((flags & 0x20) ? *slot != NULL : (!(flags & 2) || !*slot))
            *slot = written;
    }
    return 1;
}

/* W9b: the install sections this INF reaches from S through AlsoInstall,
 * each once however long the chain or whatever its cycles (a work list).
 * Their AddReg sections count as written off the route, so none of them
 * is rewritten; the values they leave, in the order reached, are returned
 * for a section whose own AddReg set names no image. */
static int also_install_walk_95(Inf *in, Section *s, const char **data, const char **loader)
{
    Section *work = s, *next, *also, *reg;
    Line *a, *b;
    const char *name;
    size_t i, j;
    int native = 0;
    unsigned mark = ++in->also95_pass;
    if (!s)
        return 1;
    s->also95_mark = mark;
    s->also95_next = NULL;
    while (work) {
        next = work->also95_next;
        for (a = work->first; a; a = a->next) {
            if (!split(in, a))
                return 0;
            if (!equal(a->key, "AlsoInstall"))
                continue;
            for (i = 0; i < a->count; ++i) {
                name = also_install_local(in, value(in, field(a, i)));
                also = name ? section(in, name) : NULL;
                if (!also || also->also95_mark == mark)
                    continue;
                also->also95_mark = mark;
                for (b = also->first; b; b = b->next) {
                    if (!split(in, b))
                        return 0;
                    if (!equal(b->key, "AddReg"))
                        continue;
                    for (j = 0; j < b->count; ++j) {
                        reg = section(in, value(in, field(b, j)));
                        if (!reg)
                            continue;
                        if (!scan_addreg_95(in, reg, data, loader, &native))
                            return 0;
                    }
                }
                also->also95_next = next;
                next = also;
            }
        }
        work = next;
    }
    return 1;
}

/* W9b on Windows 95: an install section written for 98's WDM audio route
 * names its image with NTMPDriver and takes DevLoader (*ntkern and
 * MMDEVLDR) from the shared registration of wdmaudio.inf, or names a 98
 * loader itself. Windows 95 has no wdmaudio.inf and no NTKERN; the section
 * gets W9a's loader section, DevLoader *WDMKIT and the image NTMPDriver
 * names first, which takes precedence over a .Services image for 9x. A
 * section that already names *WDMKIT, or another vendor's loader, is left
 * as written (record 0178). */
static Line *folder_line(Inf *e, const char *list);

/* 1 when a [DestinationDirs] value names a folder WINWDM.386 looks in for
 * an image (vxd_pnp.c loadImage: SYSTEM32\DRIVERS, then SYSTEM): 10 with
 * system32\drivers or system, 11, or 12 and 13 with no subdirectory, which
 * W5 and W6 make system32\drivers. */
static const char *plain_folder(Inf *in, const char *folder);

static int image_folder_95(Inf *in, Line *d)
{
    const char *sub;
    unsigned long id;
    char *end;
    if (!d)
        return 0;
    id = strtoul(value(in, field(d, 0)), &end, 10);
    if (*end)
        return 0;
    sub = d->count > 1 ? plain_folder(in, value(in, field(d, 1))) : "";
    /* 12 and 13 only as directory_line rewrites them, by their exact text:
     * another spelling of 12 is left as written, SYSTEM\\IOSUBSYS on 95. */
    if (!*sub)
        return id == 11 || equal(value(in, field(d, 0)), "12") || equal(value(in, field(d, 0)), "13");
    return id == 10 && (equal(sub, "system32\\drivers") || equal(sub, "system"));
}

/* Where the package holds the file a copy list names as its source: its
 * path in the converted folder, or NAME when a cabinet keeps it, which the
 * converter does not open; NULL when it is missing. */
static const char *source_path(Inf *in, const char *name)
{
    File *media = NULL;
    char *path, *p;
    int found;
    in->source_test = 1;
    found = source_file(in, name, &media);
    in->source_test = 0;
    in->source_cabinet = found && !media;
    if (!found || !media)
        return found ? name : NULL;
    path = slice(&in->mem, media->path, strlen(media->path));
    if (!path) {
        in->mem.failed = 1;
        return NULL;
    }
    for (p = path; *p; ++p)
        if (*p == '/')
            *p = '\\';
    return path;
}

static int group_names_file(Inf *in, Line *first);
static int wdf_coinstaller(const char *s);

/* copyfiles_line leaves the whole line out: it names nothing but the
 * framework's co-installer. */
static int copy_line_dropped(Inf *in, Line *l)
{
    const char *item;
    size_t i;
    for (i = 0; i < l->count; ++i) {
        item = copy_item(in, l->fields[i]);
        if (*item != '@' || !wdf_coinstaller(item + 1))
            return 0;
    }
    return l->count != 0;
}

/* A folder without "." steps and doubled or trailing backslashes. */
static const char *plain_folder(Inf *in, const char *folder)
{
    char *out = slice(&in->mem, folder, strlen(folder)), *p = out;
    if (!out) {
        in->mem.failed = 1;
        return folder;
    }
    while (*folder == '\\' || (*folder == '.' && (!folder[1] || folder[1] == '\\')))
        ++folder;
    for (; *folder; ++folder) {
        if (*folder == '\\' && (!folder[1] || folder[1] == '\\'))
            continue;
        if (*folder == '\\' && folder[1] == '.' && (!folder[2] || folder[2] == '\\')) {
            ++folder;
            continue;
        }
        *p++ = *folder;
    }
    *p = 0;
    return out;
}

/* A folder on NT as "%number%\\sub", its one spelling for the system's own
 * folder and the drivers' below it. */
static const char *nt_folder(Inf *in, const char *folder)
{
    const char *sub;
    folder = plain_folder(in, folder);
    sub = starts(folder, "%10%\\system32");
    if (sub && (!*sub || *sub == '\\'))
        folder = join(&in->mem, "%11%", "", sub);
    sub = starts(folder, "%11%\\drivers");
    if (sub && (!*sub || *sub == '\\'))
        folder = join(&in->mem, "%12%", "", sub);
    return folder;
}

/* Whether a DestinationDirs line names the folder WHERE: LOADER_95 for one
 * WINWDM.386 looks in, NULL for any, else as nt_folder gives it. */
static const char LOADER_95[] = "95";
/* The same folders, for a filter: a copy counts only from a list written for
 * the target, and only when it puts a file where none is (W8). */
static const char FILTER_9X[] = "9x";

static int copied_to(Inf *in, Line *d, const char *where)
{
    const char *sub;
    char number[16];
    if (!where)
        return 1;
    if (where == LOADER_95 || where == FILTER_9X)
        return image_folder_95(in, d);
    if (!d)
        return 0;
    sub = d->count > 1 ? value(in, field(d, 1)) : "";
    sprintf(number, "%%%lu%%", strtoul(value(in, field(d, 0)), NULL, 10) & 0xffffffffUL);
    return equal(nt_folder(in, *sub ? join(&in->mem, number, "\\", sub) : number), where);
}

/* One copy of the file looked for: 1 when it is the answer. A filter's
 * copies are all read, as two sources would end under one name on 9x. */
static int copy_found(Inf *in, const char *path, const char *where)
{
    if (where != FILTER_9X)
        return 1;
    in->filter_two |= in->filter_source && !equal(in->filter_source, path);
    in->filter_source = path;
    return 0;
}

/* A copy that only replaces a file (COPYFLG_REPLACEONLY): no filter's file by
 * itself, but another source under the same name. */
static void copy_over(Inf *in, const char *path)
{
    if (!path)
        return;
    in->filter_two |= in->filter_over && !equal(in->filter_over, path);
    in->filter_over = path;
}

/* The path of the source file the install section's own CopyFiles copy the
 * image (a leaf name) from, by its name or its 8.3 form, in the package;
 * NULL when there is none. Only a copy into WHERE counts (copied_to).
 * LOADER_95: Windows 95 reads no AlsoInstall, so a copy only there is never
 * made, nor one on a later CopyFiles line that merge_items leaves apart. */
static const char *copied_from(Inf *in, Section *s, const char *image, const char *where)
{
    int apart = -1;
    Line *l, *f;
    Section *list;
    const char *item, *name, *source, *path, *flags;
    size_t i;
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return NULL;
        if (!equal(l->key, "CopyFiles"))
            continue;
        if (apart < 0)
            apart = group_names_file(in, l);
        for (i = 0; i < l->count; ++i) {
            item = copy_item(in, l->fields[i]);
            if (*item == '@') {
                if ((equal(item + 1, image) || equal(short83(in->run, item + 1), image)) &&
                    copied_to(in, folder_line(in, "DefaultDestDir"), where) &&
                    (path = source_path(in, item + 1)) != NULL && copy_found(in, path, where))
                    return path;
                continue;
            }
            if (where == FILTER_9X && !matching_section(in, item))
                continue;       /* not written for this target (follow) */
            list = section(in, item);
            if (!copied_to(in, folder_line(in, item) ? folder_line(in, item) :
                           folder_line(in, "DefaultDestDir"), where))
                continue;
            for (f = list ? list->first : NULL; f; f = f->next) {
                if (!split(in, f))
                    return NULL;
                name = value(in, field(f, 0));
                source = value(in, field(f, 1));
                if (!*source)
                    source = name;
                flags = value(in, field(f, 3));         /* decimal or 0x, as W27 reads it */
                if (where == FILTER_9X && (strtoul(flags, NULL, starts(flags, "0x") ? 16 : 10) & 0x400)) {
                    if (equal(name, image) || equal(short83(in->run, name), image))
                        copy_over(in, source_path(in, source));
                    continue;
                }
                if ((equal(name, image) || equal(short83(in->run, name), image)) &&
                    (path = source_path(in, source)) != NULL && copy_found(in, path, where))
                    return path;
            }
        }
        if ((where == LOADER_95 || where == FILTER_9X) && apart && !copy_line_dropped(in, l))
            return NULL;
    }
    return NULL;
}

/* The same for an NT target, where a section AlsoInstall names may do the
 * copying: only those this section reaches count, as another device's section
 * may copy another file under the same name. FILE is the image with the
 * folder it runs from, or alone for the drivers' folder: a copy into that
 * folder comes before one of the same name elsewhere. */
static const char *package_source(Inf *in, Section *s, const char *file)
{
    const char *data = NULL, *loader = NULL, *source = NULL, *image = basename_of(file), *where = "%12%";
    Section *t;
    int any;
    if (image - file > 1)
        where = nt_folder(in, slice(&in->mem, file, (size_t)(image - file - 1)));
    in->source_cabinet = 0;
    if (!also_install_walk_95(in, s, &data, &loader))
        return NULL;
    for (any = 0; !source && any < 2; ++any, where = NULL) {
        source = copied_from(in, s, image, where);
        for (t = in->first; t && !source; t = t->next)
            if (t->also95_mark == in->also95_pass)
                source = copied_from(in, t, image, where);
    }
    return source;
}

/* Whether installing section S on 9x copies IMAGE to a folder of drivers: by
 * itself, or by a section its Needs or AlsoInstall reaches, which Windows 95
 * is not taken to read; 0 too where two copies bring two files. */
static int copies_driver_9x(Inf *in, Section *s, const char *image)
{
    Section *work = s, *next, *found;
    Line *a;
    const char *name;
    size_t i;
    in->filter_source = in->filter_over = NULL;
    in->filter_two = 0;
    s->also95_mark = ++in->also95_pass;
    s->also95_next = NULL;
    for (; work; work = next) {
        next = work->also95_next;
        copied_from(in, work, image, FILTER_9X);
        for (a = in->run->os == W95 ? NULL : work->first; a; a = a->next) {
            if (!split(in, a))
                return 0;
            /* With an Include the name can be a system INF's, which W7
             * changes or takes out: not counted. */
            if (!equal(a->key, "AlsoInstall") && (!equal(a->key, "Needs") || lookup(in, work, "Include")))
                continue;
            for (i = 0; i < a->count; ++i) {
                name = value(in, field(a, i));
                if (equal(a->key, "AlsoInstall"))
                    name = also_install_local(in, name);
                /* Only a section that is written for this target (follow). */
                found = name && matching_section(in, name) ? section(in, name) : NULL;
                /* A model's own section, written under another name, is not
                 * found by the entry any more. */
                if (!found || found->also95_mark == in->also95_pass ||
                    (found->output && !equal(found->output, found->name)))
                    continue;
                found->also95_mark = in->also95_pass;
                found->also95_next = next;
                next = found;
            }
        }
    }
    return in->filter_source && !in->filter_two &&
           (!in->filter_over || equal(in->filter_over, in->filter_source));
}

/* W16 on NT 3.1 to 4.0 for an INF that has no service: the image its AddReg
 * set names in NTMPDriver, as a 98 INF does, hosted under the image's own
 * name from the file its copy list takes it from. */
static void hosted_image_nt(Inf *in, Section *s)
{
    Line *a;
    size_t i;
    const char *data = NULL, *loader = NULL, *image, *dot, *source, *name;
    int native = 0;
    if (!InfConvTargets[in->run->os].nt || in->run->os > NT4 || s->serviced)
        return;
    for (a = s->first; a; a = a->next) {
        if (!split(in, a))
            return;
        if (!equal(a->key, "AddReg"))
            continue;
        for (i = 0; i < a->count; ++i)
            if (!scan_addreg_95(in, section(in, value(in, field(a, i))), &data, &loader, &native))
                return;
    }
    if (!data || !*data)
        return;
    image = first_image(in, data);
    image = basename_of(image ? image : data);
    source = package_source(in, s, image);
    dot = strrchr(image, '.');
    if (!dot || dot == image)
        return;
    name = slice(&in->mem, image, (size_t)(dot - image));
    if (!source) {
        note(in->run, 1, "W16 the install section copies no file of this package as its driver; "
             "no HOSTCTL step is given: ", image);
        one_driver(in, name, image, image);
        return;
    }
    s->plan_service = name;
    s->plan_image = image;
    s->plan_source = source;
    s->plan_cabinet = in->source_cabinet;
    hosted_file_step(in, name, source, image);
}

/* A .Services image beside an NTMPDriver that cannot be used keeps its
 * registration only when the section itself copies it: the copy may be in
 * the sections AlsoInstall names, which Windows 95 does not read. */
static void keep_service_95(Inf *in, Section *s)
{
    if (s->w9_image && !copied_from(in, s, s->w9_image, LOADER_95))
        s->w9_image = NULL;
}

static void media_loader_95(Inf *in, Section *s)
{
    Line *a;
    Section *reg;
    size_t i;
    const char *data = NULL, *loader = NULL, *also_data = NULL, *also_loader = NULL, *image;
    int native = 0, route;
    if (in->run->os != W95)
        return;
    for (a = s->first; a; a = a->next) {
        if (!split(in, a))
            return;
        if (!equal(a->key, "AddReg"))
            continue;
        for (i = 0; i < a->count; ++i)
            if (!scan_addreg_95(in, section(in, value(in, field(a, i))), &data, &loader, &native))
                return;
    }
    /* What AlsoInstall reaches applies where the section's own set names
     * nothing (the 9x setup engine reads AlsoInstall only on 98 and Me). */
    if (!also_install_walk_95(in, s, &also_data, &also_loader))
        return;
    /* An image named only there is not registered for 95, whose setup
     * engine does not read AlsoInstall: the files it needs are copied by
     * those sections too. The section is left as written. */
    if ((!data || !*data) && also_data && *also_data) {
        note(in->run, 1, "W9b NTMPDriver only through AlsoInstall, which Windows 95 does not read; "
             "the section is left as written: ", s->name);
        keep_service_95(in, s);
    }
    /* Only the section's own loader counts: AlsoInstall is not read on 95.
     * Data that is no string, or an empty one, names no loader. */
    (void)also_loader;
    if (loader && !*loader)
        loader = NULL;
    /* No loader, or 98's own (*ntkern, MMDEVLDR): another vendor's loader
     * is the INF's choice and stays. */
    route = data && *data && (!loader || loader_98(in, loader));
    if (route) {
        image = first_image(in, data);
        image = short83(in->run, image ? image : data);
        if (!image || !copied_from(in, s, image, LOADER_95)) {
            note(in->run, 1, "W9b the image NTMPDriver names is not copied from the package by the install section "
                 "itself, which Windows 95 needs; the section is left as written: ", s->name);
            route = 0;
            keep_service_95(in, s);
        }
    }
    if (loader && !route && !loader_98(in, loader) && !equal(loader, "*WDMKIT")) {
        /* Another vendor's loader stays, and a .Services image gets no
         * second registration over it. */
        note(in->run, 1, "W9b another loader kept as written: ", loader);
        s->w9_image = NULL;
    }
    if (data && *data && equal(loader, "*WDMKIT") && s->w9_image) {
        /* The INF's own *WDMKIT registration stands; a .Services image
         * gets no second one. */
        note(in->run, 0, "W9b the INF's own *WDMKIT registration kept: ", s->name);
        s->w9_image = NULL;
    }
    for (a = s->first; a; a = a->next) {
        if (!equal(a->key, "AddReg"))
            continue;
        for (i = 0; i < a->count; ++i) {
            reg = section(in, value(in, field(a, i)));
            if (!reg)
                continue;
            if (route) {
                ++reg->media95_users;
                reg->media95_native |= native;
            }
        }
    }
    if (!route)
        return;
    s->media95 = 1;
    image = first_image(in, data);
    image = short83(in->run, image ? image : data);
    if (s->w9_image && !equal(s->w9_image, image))
        note(in->run, 1, "W9b NTMPDriver's image used, not the service's: ", image);
    s->w9_image = image;
}

static void install_closure(Inf *in, Section *s, const char *base)
{
    Run *r = in->run;
    Section *extra;
    Line *l;
    size_t i;
    int drop;
    const char *text;
    if (s->used)
        return;
    if (!InfConvTargets[r->os].nt && !equal(s->name, base) && !ends(s->name, ".Win")) {
        s->output = base;
        change(in, "S6", s, s->name, s->output, "9x install section name");
    }
    enqueue(in, s, OTHER);
    for (i = 0; i < COUNT(siblings); ++i) {
        extra = decorated(in, s->name, siblings[i]);
        if (!extra)
            continue;
        if (!i)
            service_info(in, s, extra);
        drop = sibling_drop(r, i);
        /* 9x reads the .HW sibling, where a driver names its filters and
         * keeps its device's settings. */
        if (drop == 8 && equal(siblings[i], ".HW"))
            drop = 0;
        if (drop) {
            if (drop == 14 && r->os <= NT4)
                note(r, 0, "W14 KMDF: ", "HOSTCTL kmdf register 1");
            for (l = extra->first; l; l = l->next) {
                if (!split(in, l))
                    return;
                in->current = l;
                if (drop == 14 && (equal(l->key, "UmdfService") ||
                                   equal(l->key, "UmdfLibraryVersion")))
                    continue;
                change(in, drop == 13 ? "W13" : drop == 14 ? "W14" : "W8",
                       extra, l->raw, NULL, "target setup route");
                if (drop == 14 && equal(l->key, "KmdfService")) {
                    Line *v = lookup(in, section(in, value(in, field(l, 1))), "KmdfLibraryVersion");
                    if (v) {
                        const char *version = value(in, field(v, 0));
                        char *minor;
                        unsigned long major = strtoul(version, &minor, 10);
                        if (major > 1 || (major == 1 && *minor == '.' &&
                            strtoul(minor + 1, NULL, 10) > 11))
                            note(r, 1, "W14 KMDF version above 1.11: ", version);
                    }
                }
            }
            if (drop != 14)
                continue;
            for (l = extra->first; l; l = l->next)
                if (equal(l->key, "UmdfService") || equal(l->key, "UmdfLibraryVersion"))
                    break;
            if (!l)
                continue;
        }
        if (!equal(s->name, s->output)) {
            text = join(&in->mem, s->output, "", siblings[i]);
            if (text)
                extra->output = text;
        }
        extra->install_parent = s;
        extra->install_suffix = siblings[i];
        enqueue(in, extra, OTHER);
    }
    media_loader_95(in, s);
    hosted_image_nt(in, s);
}

/* S9: 1 when no device is chosen or the model line carries a chosen ID
 * (its hardware ID or a compatible ID, without regard to case); with
 * mark, each chosen ID found is marked, once the line is kept. */
/* S9: 1 when key's first n characters are name as /devices prints it
 * (a control character, a tab among them, printed as a space), so that a
 * /model key read from the listing selects its row. */
static int same_listed(const char *key, const char *name, size_t n)
{
    size_t i;
    for (i = 0; i < n; ++i)
        if (key[i] != ((unsigned char)name[i] < 32 ? ' ' : name[i]))
            return 0;
    return 1;
}

static int chosen_device(Inf *in, const Section *models, Line *model, int mark)
{
    Run *r = in->run;
    size_t i, j;
    int found = 0;
    char number[24];
    if (!r->device_count)
        return 1;
    sprintf(number, "%lu", model->number);
    for (j = 0; j < r->device_count; ++j) {
        const char *key = r->devices[j], *bar, *last;
        if (r->device_model[j]) {
            /* /model:INF|models section|line, the window's key of one row. */
            bar = strchr(key, '|');
            last = strrchr(key, '|');
            if (!bar || last == bar || (size_t)(bar - key) != strlen(in->inf) ||
                strncmp(key, in->inf, (size_t)(bar - key)) ||
                (size_t)(last - bar - 1) != strlen(models->name) ||
                !same_listed(bar + 1, models->name, (size_t)(last - bar - 1)) ||
                strcmp(last + 1, number))
                continue;
        } else {
            for (i = 1; i < model->count; ++i)
                if (equal(value(in, model->fields[i]), key))
                    break;
            if (i == model->count)
                continue;
        }
        if (mark)
            r->device_hit[j] = 1;
        found = 1;
    }
    return found;
}

/* /devices: one line per model line the conversion would keep, its fields
 * separated by tabs: INF, hardware ID, install section, description,
 * compatible IDs (separated by commas), models section, line number (the
 * last three of INF, models section and line are /model's key). Text is
 * printed in ASCII; a tab or other control character inside a field becomes
 * a space, so that every line has exactly seven fields. */
static void list_field(Buffer *b, const char *text, int first)
{
    size_t at;
    if (!first)
        add(b, "\t");
    at = b->n;
    add(b, text ? text : "");
    for (; !b->failed && at < b->n; ++at)
        if ((unsigned char)b->s[at] < 32)
            b->s[at] = ' ';
}

static void list_device(Inf *in, const Section *models, Line *model, const char *install)
{
    Run *r = in->run;
    Buffer b = {0}, text = {0}, ids = {0};
    size_t i;
    char number[24];
    int quiet = in->quiet;
    list_field(&b, in->inf, 1);
    list_field(&b, model->count > 1 ? value(in, model->fields[1]) : "", 0);
    list_field(&b, install, 0);
    in->quiet = 1;
    ascii_form(in, "", &text, value(in, model->key), 0);
    in->quiet = quiet;
    if (model->commented)
        add(&text, INFCONV_COMMENTED_ROW);
    if (text.failed)
        b.failed = 1;
    list_field(&b, text.s, 0);
    for (i = 2; i < model->count; ++i) {
        if (i > 2)
            add(&ids, ",");
        add(&ids, value(in, model->fields[i]));
    }
    if (ids.failed)
        b.failed = 1;
    list_field(&b, ids.s, 0);
    /* The row's key for /model: the models section and the line number. */
    sprintf(number, "%lu", model->number);
    list_field(&b, models->name, 0);
    list_field(&b, number, 0);
    add(&b, "\r\n");
    if (b.failed)
        in->mem.failed = 1;
    else if (r->io->output)
        r->io->output(r->io->context, b.s);
    free(text.s);
    free(ids.s);
    free(b.s);
}

/* A driver whose file in the package has another name than its service gives
 * it: write_plan copies it to a folder of its own, under the name HOSTCTL is
 * given; one whose name ends in "_" with the packed name, which HOSTCTL looks
 * for and which Windows' unpacker copies as it is when it is not packed. The
 * path of the unpacked one. */
static const char *plan_copy(Inf *in, const char *source, const char *image)
{
    Run *r = in->run;
    Renamed *n;
    char folder[24] = "HOSTED", *from = slice(&r->mem, source, strlen(source)), *to, *p;
    const char *file;
    unsigned tried = 0;
    for (p = from; p && *p; ++p)
        if (*p == '\\')
            *p = '/';
    for (;;) {
        file = join(&r->mem, folder, "/", image);
        to = file ? slice(&r->mem, file, strlen(file)) : NULL;
        if (!from || !to)
            return NULL;
        if (ends(source, "_"))
            to[strlen(to) - 1] = '_';
        for (n = r->renames; n && !equal(n->given, to) && !equal(n->file, file); n = n->next)
            ;
        if (n && equal(n->source, from) && equal(n->given, to))
            return file;
        if (!n && !get(&r->files, folder) && !get(&r->files, to) && !get(&r->files, file))
            break;
        sprintf(folder, "HOSTED%u", ++tried);
    }
    n = allocate(&r->mem, sizeof(*n));
    if (!n)
        return NULL;
    n->source = from;
    n->given = to;
    n->file = file;
    n->next = r->renames;
    r->renames = n;
    return file;
}

/* /plan: one line for each model line that was written, its fields separated
 * by tabs: the service, the driver's file in the package as HOSTCTL is given
 * it, the INF, the line's /model key, the first hardware ID and the
 * description. On a system with an installer of its own the first two can be
 * empty. A file in a cabinet is "*". */
static void plan_lines(Inf *in)
{
    Run *r = in->run;
    Planned *p;
    for (p = in->planned; p && !in->mem.failed; p = p->next) {
        const Section *s = p->install;
        const char *file = "", *key, *source = s->plan_source;
        char number[24];
        Buffer text = {0};
        int quiet = in->quiet;
        if (source && s->plan_cabinet)
            file = "*";
        else if (source) {
            size_t folder = (size_t)(basename_of(source) - source);
            const char *leaf = source + folder;
            if (equal(leaf, s->plan_image))
                file = source;
            else
                file = plan_copy(in, source, s->plan_image);
            if (!file) {
                in->mem.failed = 1;
                return;
            }
        }
        sprintf(number, "%lu", p->model->number);
        key = join(&in->mem, join(&in->mem, in->inf, "|", p->models->name), "|", number);
        in->quiet = 1;
        ascii_form(in, "", &text, value(in, p->model->key), 0);
        in->quiet = quiet;
        add(&r->planned, "model=");
        list_field(&r->planned, s->plan_service, 1);
        list_field(&r->planned, file, 0);
        list_field(&r->planned, in->inf, 0);
        list_field(&r->planned, key, 0);
        list_field(&r->planned, p->model->count > 1 ? value(in, p->model->fields[1]) : "", 0);
        list_field(&r->planned, text.s, 0);
        add(&r->planned, "\r\n");
        if (text.failed || r->planned.failed)
            in->mem.failed = 1;
        free(text.s);
    }
}

static int models(Inf *in, Section *manufacturer)
{
    Run *r = in->run;
    Section *chosen, *install, *output;
    Line *l, *model;
    const char *base, *name, *text, *id;
    size_t count, i;
    int generic;
    if (!manufacturer)
        return 1;
    for (l = manufacturer->first; l; l = l->next) {
        if (!split(in, l))
            return 0;
        in->current = l;
        base = value(in, field(l, 0));
        if (!*l->key || !*base)
            continue;
        chosen = choose(in, l, base);
        if (!chosen) {
            change(in, "S4", manufacturer, l->raw, NULL, "no models for this platform");
            continue;
        }
        chosen->models_role = 1;
        if (chosen->install_role) {
            if (!r->refusal)
                r->refusal = join(&r->mem, "S5 the models section ", chosen->name,
                                  " is also an install section; nothing is written.\r\n");
            return 0;
        }
        if (r->list_devices) {
            if (chosen->listed)
                continue;
            chosen->listed = 1;
        }
        if (!chosen->used) {
            name = r->x64 ? join(&in->mem, base, ".", "NTamd64") : base;
            if (!name)
                return 0;
            count = in->models;
            /* S3: a generic section serves x64 only through PE32+ images. */
            generic = in->generic;
            for (model = chosen->first; model; model = model->next) {
                if (!split(in, model))
                    return 0;
                in->current = model;
                if (!*model->key)
                    continue;
                if (!chosen_device(in, chosen, model, 0)) {
                    ++in->unchosen;
                    logv(r, "model", in->inf, " [", chosen->name, "] line ", number(in, model),
                         " left out: S9 no chosen device ID", (char *)NULL);
                    continue;
                }
                text = value(in, field(model, 0));
                install = install_section(in, text);
                if (!install || (generic && install->fallback_probe != 1)) {
                    change(in, "S6", chosen, model->raw, NULL, "no compatible install section");
                    logv(r, "model", in->inf, " [", chosen->name, "] line ", number(in, model),
                         " dropped: no install section ", text, " for the target", (char *)NULL);
                    continue;
                }
                chosen_device(in, chosen, model, 1);
                if (r->list_devices) {
                    list_device(in, chosen, model, install->name);
                    continue;
                }
                logv(r, "model", in->inf, " [", chosen->name, "] line ", number(in, model),
                     " kept: install section ", install->name, (char *)NULL);
                if (model->commented) {
                    /* S10: only a line that is written is reported. */
                    const char *what = join(&in->mem, in->inf, " [", chosen->name);
                    what = what ? join(&in->mem, what, "] line ", number(in, model)) : NULL;
                    what = what ? join(&in->mem, what, ": ", model->raw) : NULL;
                    if (!what)
                        return 0;
                    note(r, 0, "S10 model line enabled from a comment for the chosen device: ", what);
                }
                /* S5: a models section is written as models; one named as
                 * an install section too has no single written form. */
                install->install_role = 1;
                if (install == chosen || install->models_role) {
                    if (!r->refusal)
                        r->refusal = join(&r->mem, "S5 the models section ", install->name,
                                      " is also an install section; nothing is written.\r\n");
                    return 0;
                }
                install_closure(in, install, text);
                in->current = model;
                out_line(in, chosen, model->raw);
                ++in->models;
                if (r->plan) {
                    Planned *p = allocate(&in->mem, sizeof(*p));
                    if (!p)
                        return 0;
                    p->next = NULL;
                    p->models = chosen;
                    p->install = install;
                    p->model = model;
                    if (!in->planned_last)
                        in->planned_last = &in->planned;
                    *in->planned_last = p;
                    in->planned_last = &p->next;
                }
                for (i = 1; i < model->count; ++i) {
                    id = value(in, model->fields[i]);
                    put(&in->mem, &in->ids, id, chosen);
                }
            }
            if (count == in->models)
                continue;
            output = get(&in->model_outputs, name);
            if (output) {
                if (chosen->rewrite.failed)
                    return 0;
                append(&output->rewrite, chosen->rewrite.s, chosen->rewrite.n);
                chosen->used = 1;
                chosen->kind = MODELS;
                chosen->output = NULL;
            } else {
                if (!put(&in->mem, &in->model_outputs, name, chosen))
                    return 0;
                chosen->output = name;
                enqueue(in, chosen, MODELS);
            }
        }
        text = r->x64 ? join(&in->mem, base, ",", "NTamd64") : base;
        if (!text)
            return 0;
        text = join(&in->mem, l->key, " = ", text);
        in->current = l;
        out_line(in, manufacturer, text);
        if (text && strcmp(text, l->raw))
            change(in, "S5", manufacturer, l->raw, text, "target models section");
    }
    return !in->mem.failed;
}


static int wdf_coinstaller(const char *s)
{
    const char *base = s, *p;
    while (*base) {
        p = starts(base, "WdfCoInstaller");
        if (p) {
            while (*p && *p != '"' && *p != ',' && !whitespace(*p)) {
                const char *end = starts(p, ".dll");
                if (end && (!*end || *end == '"' || *end == ',' || whitespace(*end)))
                    return 1;
                ++p;
            }
        }
        ++base;
    }
    return 0;
}

static const char *dir_tokens(Inf *in, Section *s, const char *raw)
{
    const char *p = raw, *base = raw, *result;
    Buffer b = {0};
    while ((p = strchr(p, '%')) != NULL) {
        if (p[1] == '%') {
            p += 2;
        } else if (!strncmp(p, "%13%", 4)) {
            append(&b, base, (size_t)(p - base));
            add(&b, "%12%");
            base = p += 4;
        } else {
            const char *end = strchr(p + 1, '%');
            if (!end)
                break;
            p = end + 1;
        }
    }
    if (!b.s && !b.failed)
        return raw;
    add(&b, base);
    result = b.failed ? NULL : slice(&in->mem, b.s, b.n);
    free(b.s);
    if (result)
        change(in, "W5", s, raw, result, "driver store directory becomes drivers directory");
    else
        in->mem.failed = 1;
    return result;
}

static const char *directory_line(Inf *in, Section *s, Line *l)
{
    const char *id = value(in, field(l, 0)), *result = l->raw, *before;
    int remap = equal(id, "13"), driver = equal(id, "12") || remap;
    if (remap) {
        result = field_replace(in, l, 0, "12");
        change(in, "W5", s, l->raw, result, "driver store directory becomes drivers directory");
    }
    if (!InfConvTargets[in->run->os].nt && driver) {
        before = result;
        if (l->count > 1 && *field(l, 1)) {
            const char **fields = allocate(&in->mem, l->count * sizeof(*fields));
            const char *folder = value(in, field(l, 1));
            if (!fields)
                return NULL;
            memcpy(fields, l->fields, l->count * sizeof(*fields));
            fields[0] = "10";
            fields[1] = join(&in->mem, "\"system32\\drivers", "\\", folder);
            if (fields[1])
                fields[1] = join(&in->mem, fields[1], "", "\"");
            result = with_fields(in, l->key, fields, l->count);
        } else if (l->count > 1) {
            const char **fields = allocate(&in->mem, l->count * sizeof(*fields));
            if (!fields)
                return NULL;
            memcpy(fields, l->fields, l->count * sizeof(*fields));
            fields[0] = "10";
            fields[1] = "system32\\drivers";
            result = with_fields(in, l->key, fields, l->count);
        } else {
            result = field_replace(in, l, 0, "10,system32\\drivers");
        }
        change(in, "W6", s, before, result, "9x loader search path");
    }
    return result;
}

/* W9b on Windows 95: 98's WDM audio registrations of the sound device's
 * own key. Windows 95 has no WDMAUD.DRV; WINWDM.386 publishes the hosted
 * audio as a MEDIA child of its own that names WDMWAV16.DRV, which
 * Windows 95's MMDEVLDR loads (record 0049), so the device's key keeps no
 * WDMAUD.DRV registration (record 0178). */
static int wdmaud_key(const char *subkey)
{
    return starts(subkey, "Drivers\\") && ends(subkey, "\\wdmaud.drv");
}

/* The first image of an NTMPDriver list, which names the function driver
 * first and filters after it; NULL when the list has one name. */
static const char *first_image(Inf *in, const char *data)
{
    const char *comma = strchr(data, ',');
    char *name;
    if (!comma)
        return NULL;
    name = slice(&in->mem, data, (size_t)(comma - data));
    if (!name) {
        in->mem.failed = 1;
        return NULL;
    }
    name = trim(name);
    return *name ? name : NULL;
}

/* Only an AddReg section that install sections on the hosted audio route
 * name, and no other install section, is rewritten; a section shared with
 * one off the route is written as it stands and reported. */
/* 1 when a section's name carries an NT decoration (.NT, .NTx86,
 * .NTia64, .NTamd64, .NTarm, .NTarm64) after its first component: the
 * setup engine of Windows 95 does not install such a section in place of
 * the undecorated one. */
static int nt_decorated(const char *name)
{
    static const char *const arch[] = { "", "x86", "ia64", "amd64", "arm", "arm64" };
    const char *dot, *rest;
    size_t i;
    for (dot = strchr(name, '.'); dot; dot = strchr(dot + 1, '.')) {
        rest = starts(dot + 1, "nt");
        if (!rest)
            continue;
        for (i = 0; i < sizeof(arch) / sizeof(arch[0]); ++i) {
            const char *end = *arch[i] ? starts(rest, arch[i]) : rest;
            if (end && (!*end || *end == '.'))
                return 1;
        }
    }
    return 0;
}

/* Counts, once, every AddReg, DelReg and BitReg entry of the INF that
 * names each section, so that a section named by anything other than the
 * hosted audio route's install sections is seen as shared. Sections with
 * an NT decoration are not read on Windows 95 and are not counted, unless
 * one is itself on the route. */
static void count_reg_refs_95(Inf *in)
{
    Section *t, *reg;
    Line *l;
    size_t i;
    if (in->reg95_counted)
        return;
    in->reg95_counted = 1;
    for (t = in->first; t; t = t->next) {
        if (nt_decorated(t->name) && !t->used)
            continue;
        for (l = t->first; l; l = l->next) {
            if (!split(in, l)) {
                in->mem.failed = 1;
                return;
            }
            if (!equal(l->key, "AddReg") && !equal(l->key, "DelReg") && !equal(l->key, "BitReg"))
                continue;
            for (i = 0; i < l->count; ++i) {
                reg = section(in, value(in, field(l, i)));
                if (reg)
                    ++reg->reg95_refs;
            }
        }
    }
}

static const char *media_registry_95(Inf *in, Section *s, Line *l, int *done)
{
    const char *subkey = value(in, field(l, 1));
    const char *name = value(in, field(l, 2));
    const char *image, *result, *data;
    unsigned long type;
    const char *winmm = "no WDMAUD.DRV on Windows 95; WINWDM.386's MEDIA child names WDMWAV16.DRV";
    *done = 0;
    if (!s->media95_users)
        return l->raw;
    count_reg_refs_95(in);
    if (s->reg95_refs > s->media95_users) {
        if (!s->shared95_noted) {
            s->shared95_noted = 1;
            note(in->run, 1, "W9b AddReg shared with an install section off the hosted audio route, "
                 "written as it stands: ", s->name);
        }
        return l->raw;
    }
    *done = 1;
    if (!*subkey && equal(name, "AssociatedFilters")) {
        change(in, "W9b", s, l->raw, NULL, "98's WDM audio filters; not on Windows 95");
        return NULL;
    }
    if (!*subkey && equal(name, "DevLoader")) {
        change(in, "W9b", s, l->raw, NULL, "a 98 loader; the loader section names *WDMKIT");
        return NULL;
    }
    if (wdmaud_key(subkey)) {
        change(in, "W9b", s, l->raw, NULL, winmm);
        return NULL;
    }
    if (equal(subkey, "Drivers") && equal(name, "SubClasses")) {
        if (!s->media95_native) {
            change(in, "W9b", s, l->raw, NULL, winmm);
            return NULL;
        }
        note(in->run, 1, "W9b SubClasses kept for another WinMM driver: ", l->raw);
        *done = 0;
        return l->raw;
    }
    if (!*subkey && equal(name, "NTMPDriver") && l->count >= 5 && addreg_flags(in, l, &type) && string_flags(type)) {
        data = value(in, field(l, 4));
        image = first_image(in, data);
        image = short83(in->run, image ? image : data);
        if (image && !equal(image, data)) {
            if (l->count == 5 && (type & 0xffff0001UL) == 0x00020000UL) {
                /* W10's plain string, which this rewrite would otherwise skip. */
                char flag_text[12];
                const char *fields[5];
                size_t k;
                sprintf(flag_text, "0x%08lX", type & 0xffffUL);
                for (k = 0; k < 3; ++k)
                    fields[k] = l->fields[k];
                fields[3] = flag_text;
                fields[4] = inf_literal(in, image);
                result = with_fields(in, l->key, fields, COUNT(fields));
            } else
                result = field_replace(in, l, 4, inf_literal(in, image));
            change(in, "W9b", s, l->raw, result, "WINWDM.386 loads the one image named");
            return result;
        }
    }
    *done = 0;
    return l->raw;
}

enum { NEEDS_SECTIONS = 256 };         /* read for one device by the two walks below */

/* The ServiceBinary of the service that the .Services section S adds, by
 * itself or by a section of this INF that its Needs names; NULL without one,
 * and "" where these name two images or none, need another INF's section, or
 * are more than SECTIONS, those left to read. A section is
 * read once in a walk (needs_pass), also where the names go round, and a name
 * that no section has brings nothing where there is no Include to answer it. */
static const char *service_image(Inf *in, Section *s, const char *service, int *sections)
{
    const char *image = NULL, *part;
    Section *next;
    Line *l, *binary;
    size_t i;
    if (!s || s->needs_mark == in->needs_pass)
        return NULL;
    if (--*sections < 0)
        return "";
    s->needs_mark = in->needs_pass;
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return NULL;
        if (equal(l->key, "AddService") && equal(value(in, field(l, 0)), service)) {
            binary = lookup(in, section(in, value(in, field(l, 2))), "ServiceBinary");
            part = binary ? value(in, field(binary, 0)) : "";
            image = !image || equal(image, part) ? part : "";
        }
        for (i = 0; equal(l->key, "Needs") && i < l->count; ++i) {
            next = section(in, value(in, field(l, i)));
            /* What another INF's section adds is not known here; with an
             * Include even a section of this name can be meant there. */
            part = lookup(in, s, "Include") ? "" : service_image(in, next, service, sections);
            if (part)
                image = !image || equal(image, part) ? part : "";
        }
    }
    return image;
}

static const char SERVICE_DIFFERS[] = "W8 filter not registered, devices of the INF that share the list differ in this "
    "service (convert one device at a time): ";
static const char FILE_DIFFERS[] = "W8 filter not registered, not every device of the INF that shares the list copies "
    "this file (convert one device at a time): ";

static int name_hw(Inf *in, Naming **list, Section *hw)
{
    Naming *n;
    if (*list && (*list)->hw == hw)
        return 1;
    n = allocate(&in->mem, sizeof(*n));
    if (!n)
        return 0;
    n->hw = hw;
    n->next = *list;
    *list = n;
    return 1;
}

static int names_filters(Inf *in, Section *s)
{
    Line *l;
    for (l = s->names_filters ? NULL : s->first; l; l = l->next)
        if (split(in, l) && l->count > 2 && (equal(value(in, field(l, 2)), "UpperFilters") ||
                                             equal(value(in, field(l, 2)), "LowerFilters")))
            s->names_filters = 1;
    if (!s->names_filters)
        s->names_filters = 2;
    return s->names_filters == 1;
}

/* Writes the .HW section HW down at each AddReg section with a filter list that FROM, or one of
 * this INF that its Needs names, names; each is read once, also where the
 * names go round. 0 for more sections than SECTIONS. */
static int name_addreg(Inf *in, Section *hw, Section *from, int *sections)
{
    Line *l;
    Section *named;
    size_t i;
    if (from->needs_mark == in->needs_pass)
        return 1;
    if (--*sections < 0)
        return 0;
    from->needs_mark = in->needs_pass;
    for (l = from->first; l; l = l->next) {
        if (!split(in, l))
            return 1;
        for (i = 0; i < l->count; ++i) {
            named = equal(l->key, "AddReg") || equal(l->key, "Needs") ? section(in, value(in, field(l, i))) : NULL;
            if (named && !(equal(l->key, "AddReg") ? !names_filters(in, named) || name_hw(in, &named->named_by, hw) :
                           name_addreg(in, hw, named, sections)))
                return 0;
        }
    }
    return 1;
}

/* The .HW sections of the devices that are converted, once, so that a filter line finds those
 * that name its section without a walk through all the others. One that is
 * not followed to its end counts as naming every section: its device is then
 * compared, and the filter stays out where they differ. */
static void index_filters(Inf *in)
{
    Section *hw;
    if (in->filters_indexed)
        return;
    in->filters_indexed = 1;
    for (hw = in->first; hw; hw = hw->next) {
        int sections = NEEDS_SECTIONS;
        /* (one of a device that was not chosen names nothing here) */
        if (!hw->used || !hw->install_parent || !equal(hw->install_suffix, ".HW"))
            continue;
        ++in->needs_pass;
        if (!name_addreg(in, hw, hw, &sections))
            name_hw(in, &in->named_by_any, hw);
    }
}

/* The next install section whose .HW sibling names the AddReg section S, from
 * *AT on; NULL at the end. *ANY is 0 at the start. */
static Section *next_naming(Inf *in, Section *s, Naming **at, int *any)
{
    Section *hw;
    if (!*any && !*at) {
        index_filters(in);
        *at = s->named_by;
        *any = 1;
    }
    for (;;) {
        if (!*at) {
            if (*any == 2)
                return NULL;
            *any = 2;
            *at = in->named_by_any;
            continue;
        }
        hw = (*at)->hw;
        *at = (*at)->next;
        return hw->install_parent;
    }
}

/* The driver file of SERVICE for the filter lines of the AddReg section S:
 * each install section whose .HW sibling names S adds the service in its own
 * .Services sibling and copies the file itself to a folder of drivers.  NULL
 * for any other service, and with *DIFFER set where the sections that name S
 * do not agree: they name two files, or bring two under one name, or one of
 * them names none. */
static const char *service_file_9x(Inf *in, Section *s, const char *service, int *differ)
{
    const char *file = NULL, *source = NULL;
    int none = 0, any = 0;
    Naming *at = NULL;
    Section *install;
    while ((install = next_naming(in, s, &at, &any)) != NULL) {
        const char *path, *folder = "%12%", *image = NULL;
        int added = NEEDS_SECTIONS;
        ++in->needs_pass;
        path = service_image(in, decorated(in, install->name, ".Services"), service, &added);
        if (path) {
            image = basename_of(path);
            if (image - path > 1)
                folder = nt_folder(in, slice(&in->mem, path, (size_t)(image - path - 1)));
        }
        /* 9x is given the file's name alone: the service's own folder has to
         * be one the loader looks in (13, the driver store, becomes 12: W5). */
        if (!image || !ends(image, ".sys") ||
            !(equal(folder, "%12%") || equal(folder, "%11%") || equal(folder, "%13%")) || !copies_driver_9x(in, install, image))
            none = 1;
        else if (file && !(equal(file, image) && equal(source, in->filter_source)))
            *differ = 1;
        else {
            file = image;
            source = in->filter_source;
        }
    }
    *differ |= file && none;
    return none || *differ ? NULL : file;
}

/* Whether the install sections whose .HW sibling names the AddReg section S
 * copy the filter FILE themselves; 1 too where none names S.  *DIFFER is set
 * where one does and another does not. */
static int filter_copied(Inf *in, Section *s, const char *file, int *differ)
{
    int copied = 0, absent = 0, any = 0;
    const char *source = NULL;
    Naming *at = NULL;
    Section *install;
    while ((install = next_naming(in, s, &at, &any)) != NULL) {
        if (!copies_driver_9x(in, install, basename_of(file)) || (source && !equal(source, in->filter_source)))
            absent = 1;                 /* another file under this name is not this one */
        else {
            copied = 1;
            source = in->filter_source;
        }
    }
    *differ = copied && absent;
    return !absent;
}

/* One filter as 9x loads it, by its file's 8.3 name; NULL, and a warning,
 * for a service whose file is not known.  On Windows 95 NULL too for a file
 * that its device's section does not copy: WINWDM.386 loads no device whose
 * filter is not there. */
static const char *filter_9x(Inf *in, Section *s, const char *filter)
{
    int differ = 0;
    if (ends(filter, ".sys")) {
        if (in->run->os == W95 && !filter_copied(in, s, filter, &differ)) {
            note(in->run, 1, differ ? FILE_DIFFERS : "W8 filter not registered, the install section does not copy its "
                 "file: ", filter);
            return NULL;
        }
    } else {
        const char *file = service_file_9x(in, s, filter, &differ);
        if (!file) {
            note(in->run, 1, differ ? SERVICE_DIFFERS : "W8 filter not registered, it names a service: ", filter);
            return NULL;
        }
        filter = file;
    }
    return short83(in->run, filter);
}

/* A filter list given as bytes: the text they spell, each name ended by a
 * NUL; NULL where they spell none. */
static char *filter_bytes(Inf *in, Line *l, size_t *length)
{
    char *text = allocate(&in->mem, l->count + 2), *end;
    size_t i, n = 0;
    if (!text)
        return NULL;
    for (i = 4; i < l->count; ++i) {
        const char *byte = value(in, field(l, i));
        unsigned long c = strtoul(byte, &end, 16);
        if (!*byte && i + 1 == l->count)
            break;
        if (!*byte || *end || (c && (c < 0x20 || c > 0x7e)))
            return NULL;
        text[n++] = (char)c;
    }
    text[n] = 0;
    *length = n;
    return *text ? text : NULL;
}

/* A filter list for 9x, which loads each filter by its file name: a service
 * of this INF becomes its file, another one is left out, and a renamed file
 * takes its 8.3 name.  done is left 0 where the line stands as written. */
static const char *filter_line_9x(Inf *in, Section *s, Line *l, int *done)
{
    const char *flags = value(in, field(l, 3));
    const char *text, *part, *filter;
    unsigned long type;
    char *end, *bytes = NULL, hex[8];
    size_t i, kept = 0, length = 0;
    int changed = 0;

    *done = 0;
    type = strtoul(flags, &end, 0);
    if (*end || (type & 4))               /* FLG_ADDREG_DELVAL */
        return NULL;
    if ((type & 0xffff0001UL) == 1UL) {
        bytes = filter_bytes(in, l, &length);
        if (!bytes)
            return NULL;
    } else if ((type & 0xffff0001UL) != 0 && (type & 0xffff0001UL) != 0x10000UL)
        return NULL;
    text = join(&in->mem, "HKR,,", value(in, field(l, 2)), ",");
    text = text ? join(&in->mem, text, "", flags) : NULL;
    for (i = bytes ? 0 : 4; text && i < (bytes ? length : l->count); ++i) {
        filter = bytes ? bytes + i : value(in, field(l, i));
        if (bytes)
            i += strlen(filter);
        if (!*filter)
            continue;
        part = filter_9x(in, s, filter);
        if (!part) {
            changed = 1;
            continue;
        }
        if (part != filter && !equal(part, filter))
            changed = 1;
        if (bytes) {
            const char *c = part;
            do {
                sprintf(hex, ",%02x", (unsigned)(unsigned char)*c);
                text = join(&in->mem, text, "", hex);
            } while (text && *c++);
        } else {
            text = join(&in->mem, text, ",\"", part);
            text = text ? join(&in->mem, text, "", "\"") : NULL;
        }
        ++kept;
    }
    if (!text || !changed)
        return NULL;
    if (bytes)
        text = join(&in->mem, text, "", ",00");
    *done = 1;
    change(in, "W8", s, l->raw, kept ? text : NULL, "9x loads filters by file name");
    return kept ? text : NULL;
}

static const char *registry_line(Inf *in, Section *s, Line *l)
{
    const char *flags = value(in, field(l, 3));
    const char *subkey = value(in, field(l, 1));
    const char *result, *data;
    unsigned long type, number;
    char flag_text[12], bytes[12];
    const char *fields[5];
    char *end;
    size_t i;
    if (!InfConvTargets[in->run->os].nt && l->count >= 5 &&
        equal(value(in, field(l, 0)), "HKR") && !*subkey &&
        (equal(value(in, field(l, 2)), "UpperFilters") ||
         equal(value(in, field(l, 2)), "LowerFilters"))) {
        int done;
        result = filter_line_9x(in, s, l, &done);
        if (done)
            return result;
    }
    if (!InfConvTargets[in->run->os].nt && l->count >= 3 &&
        equal(value(in, field(l, 0)), "HKR") && !*subkey &&
        (equal(value(in, field(l, 2)), "CoInstallers32") ||
         equal(value(in, field(l, 2)), "EnumPropPages32"))) {
        const char *provider = value(in, field(l, 4));
        int coinstaller = equal(value(in, field(l, 2)), "CoInstallers32");
        change(in, "W22", s, l->raw, NULL, coinstaller ?
               "no co-installers on the 9x setup engine" :
               "a property page provider of Windows 2000's device manager");
        if (!get(&in->run->providers, provider) &&
            put(&in->run->mem, &in->run->providers,
                slice(&in->run->mem, provider, strlen(provider)), in->run))
            note(in->run, 1, coinstaller ?
                 "W22 co-installer not registered: 95, 98 and Me run no co-installers; "
                 "what it does at install is not done: " :
                 "W22 property page provider not registered: it is written for Windows "
                 "2000's device manager; its page is not shown: ", provider);
        return NULL;
    }
    if (in->run->os == W95 && l->count >= 3 && equal(value(in, field(l, 0)), "HKR")) {
        int done;
        result = media_registry_95(in, s, l, &done);
        if (done)
            return result;
    }
    if (InfConvTargets[in->run->os].nt || l->count < 4)
        return l->raw;
    type = strtoul(flags, &end, 0);
    if (*end)
        return l->raw;
#if ULONG_MAX > 0xffffffffUL
    if (type > 0xffffffffUL)
        return l->raw;
#endif
    switch (type & 0xffff0001UL) {
    case 0x00010001UL:
        data = value(in, field(l, 4));
        number = strtoul(data, &end, 0);
        if (*end)
            return l->raw;
        sprintf(flag_text, "0x%08lX", type & 0xffffUL);
        sprintf(bytes, "%02lX,%02lX,%02lX,%02lX", number & 255,
                (number >> 8) & 255, (number >> 16) & 255, (number >> 24) & 255);
        for (i = 0; i < 3; ++i)
            fields[i] = l->fields[i];
        fields[3] = flag_text;
        fields[4] = bytes;
        result = with_fields(in, l->key, fields, COUNT(fields));
        change(in, "W10", s, l->raw, result, "DWORD represented by four binary bytes");
        return result;
    case 0x00020000UL:
        sprintf(flag_text, "0x%08lX", type & 0xffffUL);
        result = field_replace(in, l, 3, flag_text);
        change(in, "W10", s, l->raw, result, "expandable string becomes a plain string");
        return result;
    case 0x00010000UL:
        change(in, "W10", s, l->raw, l->raw, "multi-string retained");
        break;
    }
    return l->raw;
}

static const char *control_line(Inf *in, Section *s, Line *l)
{
    const char **fields;
    size_t i, n = 0;
    const char *result;
    if (!*l->key)
        return l->raw;
    if (!InfConvTargets[in->run->os].nt && equal(l->key, "ExcludeFromSelect")) {
        /* An ID list can hide a retained model just as a wildcard can.
         * Keep every converted model available in the 9x Have Disk list. */
        change(in, "S8", s, l->raw, NULL, "keep converted models selectable on 9x");
        return NULL;
    }
    fields = allocate(&in->mem, l->count * sizeof(*fields));
    if (!fields)
        return NULL;
    for (i = 0; i < l->count; ++i) {
        const char *id = value(in, l->fields[i]);
        if (get(&in->ids, id) || equal(id, "*"))
            fields[n++] = l->fields[i];
    }
    if (n == l->count)
        return l->raw;
    result = n ? with_fields(in, l->key, fields, n) : NULL;
    change(in, "S8", s, l->raw, result, "only the written hardware IDs apply");
    return result;
}

static int includes(Inf *in, Section *s, const char *file)
{
    Line *l;
    size_t i;
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 0;
        if (!equal(l->key, "Include"))
            continue;
        for (i = 0; i < l->count; ++i)
            if (equal(value(in, l->fields[i]), file))
                return 1;
    }
    return 0;
}

static int other_machine_needs(Inf *in, Section *s)
{
    Line *l;
    size_t i;
    int found = 0;
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 1;
        if (!equal(l->key, "Needs"))
            continue;
        for (i = 0; i < l->count; ++i) {
            const char *name = value(in, l->fields[i]);
            if (equal(name, "PciASPMOptOut"))
                found = 1;
            else if (!section(in, name) &&
                     !(equal(name, "KS.Registration") && includes(in, s, "ks.inf")) &&
                     !(starts(name, "WDMAUDIO.Registration") && includes(in, s, "wdmaudio.inf")))
                return 1;
        }
    }
    return !found;
}

static int virtual_wifi_need(const char *name)
{
    return equal(name, "VWiFiBus.CopyFiles") ||
           equal(name, "VWiFiBus.Services") ||
           equal(name, "VWiFiBus.PnPFilterRegistration") ||
           equal(name, "VWiFiBus.PnPFilterRegistration.HW");
}

static const char *external_need_inf(const char *need)
{
    if (equal(need, "PciASPMOptOut"))
        return "machine.inf";
    if (equal(need, "KS.Registration"))
        return "ks.inf";
    if (starts(need, "WDMAUDIO.Registration"))
        return "wdmaudio.inf";
    if (virtual_wifi_need(need))
        return "netvwifibus.inf";
    return NULL;
}

/* An unverified external Needs may still depend on this Include.
 * Keep the pair under the ordinary warning policy. */
static int other_virtual_wifi_needs(Inf *in, Section *s)
{
    Line *l;
    size_t i;
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 1;
        if (!equal(l->key, "Needs"))
            continue;
        for (i = 0; i < l->count; ++i) {
            const char *name = value(in, field(l, i));
            const char *file = external_need_inf(name);
            if (*name && !section(in, name) && (!file || !includes(in, s, file)))
                return 1;
        }
    }
    return 0;
}

/* Mixed opt-in and opt-out sections use the v1.4 rules. */
static int inbox_aspm_opt_in(Inf *in, Section *s)
{
    Line *l;
    size_t i;
    int found = 0;
    const char *path;

    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 0;
        if (!equal(l->key, "Needs"))
            continue;
        for (i = 0; i < l->count; ++i) {
            const char *name = value(in, field(l, i));
            if (equal(name, "PciASPMOptOut"))
                return 0;
            if (equal(name, "PciASPMOptIn") && !section(in, name))
                found = 1;
        }
    }
    if (!found || !includes(in, s, "machine.inf"))
        return 0;
    path = join(&in->mem, in->run->input, "/", "machine.inf");
    return path && in->run->io->exists(in->run->io->context, path) == 0;
}

static const char *opt_in_need_inf(const char *name)
{
    if (equal(name, "PciASPMOptIn"))
        return "machine.inf";
    if (starts(name, "WDMAUDIO.Registration") &&
        !equal(name, "WDMAUDIO.Registration") && !equal(name, "WDMAUDIO.Registration.NT"))
        return NULL;
    return external_need_inf(name);
}

/* An unknown Need can come from any Include, even with a known pair nearby. */
static int other_opt_in_needs(Inf *in, Section *s, int wifi)
{
    Line *l;
    size_t i;

    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 1;
        if (!equal(l->key, "Needs"))
            continue;
        for (i = 0; i < l->count; ++i) {
            const char *name = value(in, field(l, i));
            const char *file;
            if (!*name || section(in, name))
                continue;
            file = opt_in_need_inf(name);
            if (!file || !includes(in, s, file))
                return 1;
            if (!wifi && virtual_wifi_need(name) &&
                InfConvTargets[in->run->os].nt)
                return 1;
        }
    }
    return 0;
}

static const char *include_line(Inf *in, Section *s, Line *l, int needs)
{
    const char **fields;
    const char *name, *result;
    size_t i, n = 0;
    int changed = 0, os = in->run->os;
    int opt_in = inbox_aspm_opt_in(in, s);
    fields = allocate(&in->mem, l->count * sizeof(*fields));
    if (!fields)
        return NULL;
    for (i = 0; i < l->count; ++i) {
        name = value(in, l->fields[i]);
        fields[n] = l->fields[i];
        if (!InfConvTargets[os].nt &&
            (needs ? virtual_wifi_need(name) && !section(in, name) &&
                     includes(in, s, "netvwifibus.inf") :
                     equal(name, "netvwifibus.inf") &&
                     !(opt_in ? other_opt_in_needs(in, s, 1) : other_virtual_wifi_needs(in, s)))) {
            changed = 1;
            continue;
        }
        if (!needs) {
            if (equal(name, "machine.inf") && os < VISTA &&
                !(opt_in ? other_opt_in_needs(in, s, 0) : other_machine_needs(in, s))) {
                changed = 1;
                continue;
            }
            if (*name && !equal(name, "machine.inf") && !equal(name, "ks.inf") &&
                !equal(name, "wdmaudio.inf") && !equal(name, in->inf)) {
                note(in->run, 1, "W7 Include not known on target: ", name);
                /* S9: an INF of the package that a written INF includes. */
                put(&in->run->mem, &in->run->included,
                    slice(&in->run->mem, name, strlen(name)), in->run);
            }
        } else if ((opt_in && equal(name, "PciASPMOptIn")) ||
                   (equal(name, "PciASPMOptOut") && !section(in, name) &&
                    includes(in, s, "machine.inf"))) {
            if (os < VISTA) {
                changed = 1;
                continue;
            }
            if (os == VISTA)
                note(in->run, 1, "W7 Vista availability unverified: ", name);
        } else if (equal(name, "KS.Registration") && includes(in, s, "ks.inf")) {
            if (os <= W95)
                note(in->run, 1, "W7 retained for WinWDM KS route: ", name);
        } else if ((equal(name, "WDMAUDIO.Registration") ||
                    equal(name, "WDMAUDIO.Registration.NT")) &&
                    includes(in, s, "wdmaudio.inf")) {
            const char *desired = os >= W2K ? "WDMAUDIO.Registration.NT" : "WDMAUDIO.Registration";
            if (os <= W95)
                note(in->run, 1, "W7 WDMAUDIO availability not known on target: ", name);
            else if (!equal(desired, name)) {
                fields[n] = desired;
                changed = 1;
            }
        } else if (*name && !section(in, name)) {
            note(in->run, 1, "W7 Needs not known on target: ", name);
        }
        ++n;
    }
    if (!changed)
        return l->raw;
    result = n ? with_fields(in, l->key, fields, n) : NULL;
    change(in, "W7", s, l->raw, result, "system INF sections on target");
    return result;
}

/* W7 on Windows 95: 98's AlsoInstall of the shared KS and WDM audio
 * registrations. Windows 95 has neither INF; WINWDM's own KS.SYS and
 * PORTCLS.SYS stand in, installed by its Setup (record 0178). */
static const char *also_install_95(Inf *in, Section *s, Line *l)
{
    const char **fields = allocate(&in->mem, (l->count ? l->count : 1) * sizeof(*fields));
    const char *entry, *open, *result;
    size_t i, n = 0;
    if (!fields)
        return NULL;
    for (i = 0; i < l->count; ++i) {
        entry = value(in, field(l, i));
        open = strchr(entry, '(');
        if (open && (equal(open, "(ks.inf)") || equal(open, "(wdmaudio.inf)")))
            continue;
        fields[n++] = l->fields[i];
    }
    if (n == l->count)
        return l->raw;
    result = n ? with_fields(in, l->key, fields, n) : NULL;
    change(in, "W7", s, l->raw, result,
           "no ks.inf or wdmaudio.inf on Windows 95; WINWDM's KS.SYS and PORTCLS.SYS stand in");
    return result;
}

static const char *drop_rule(Inf *in, Section *s, Line *l)
{
    int os = in->run->os;
    const char *key = l->key;
    if (os < VISTA && (equal(key, "*IfType") || equal(key, "*MediaType") ||
                       equal(key, "*PhysicalMediaType")))
        return "W11";
    if (!InfConvTargets[os].nt && (equal(key, "Characteristics") || equal(key, "BusType") ||
        equal(key, "AddProperty") || equal(key, "DelProperty")))
        return "W8";
    if (os < W10 && (equal(key, "AddComponent") || equal(key, "AddSoftware") ||
        equal(key, "AddEventProvider") || equal(key, "FeatureScore") ||
        equal(key, "AddFilter")))
        return "W13";
    if (os < VISTA && (equal(key, "AddProperty") || equal(key, "DelProperty") ||
        equal(key, "DriverPackageType") || equal(key, "DriverPackageDisplayName")))
        return "W13";
    if (os < VISTA &&
        (equal(key, "KmdfService") || equal(key, "KmdfLibraryVersion")))
        return "W14";
    if (os < VISTA && s->kind == COPYLIST &&
        wdf_coinstaller(value(in, l->raw)))
        return "W14";
    if (os < VISTA && equal(key, "CopyINF"))
        return "P3";
    return NULL;
}

static const char *coinstaller_reg(Inf *in, Section *s, Line *l, const char *text)
{
    const char **fields, *result;
    size_t i, n;
    if (!text || !equal(value(in, field(l, 2)), "CoInstallers32") || l->count <= 4)
        return text;
    for (i = 4; i < l->count; ++i)
        if (wdf_coinstaller(value(in, field(l, i))))
            break;
    if (i == l->count)
        return text;
    fields = allocate(&in->mem, l->count * sizeof(*fields));
    if (!fields)
        return NULL;
    n = i;
    memcpy(fields, l->fields, i * sizeof(*fields));
    for (++i; i < l->count; ++i)
        if (!wdf_coinstaller(value(in, field(l, i))))
            fields[n++] = field(l, i);
    result = n == 4 ? NULL : with_fields(in, l->key, fields, n);
    change(in, "W14", s, text, result, "framework coinstaller omitted");
    return result;
}

static const char *copyfiles_line(Inf *in, Section *s, Line *l)
{
    size_t i, n = 0;
    const char **fields, *name, *result, *short_name;
    Section *list;
    File *media;
    int renamed = 0;
    int omitted_framework = 0;
    fields = allocate(&in->mem, l->count * sizeof(*fields));
    if (!fields)
        return NULL;
    for (i = 0; i < l->count; ++i) {
        name = copy_item(in, field(l, i));
        fields[n] = l->fields[i];
        if (*name == '@') {
            if (in->run->os < VISTA && wdf_coinstaller(name + 1)) {
                omitted_framework = 1;
                continue;
            }
            source_file(in, name + 1, &media);
            if (media)
                folder83(in->run, media->path);
            /* W23 on 9x: a single file by its 8.3 name. */
            short_name = short83(in->run, name + 1);
            if (short_name != name + 1) {
                if (media) {
                    rename83(in, media, short_name);
                    put(&in->mem, &in->requested, short_name, media);
                }
                fields[n] = join(&in->mem, "@", "", short_name);
                renamed = 1;
            }
        } else if (*name) {
            list = section(in, name);
            if (list && matching_section(in, name) && !list->model_declared) {
                enqueue(in, list, COPYLIST);
            }
        }
        ++n;
    }
    if (n == l->count && !renamed)
        return l->raw;
    result = n ? with_fields(in, l->key, fields, n) : NULL;
    if (omitted_framework)
        change(in, "W14", s, l->raw, result, "framework coinstaller omitted");
    if (renamed)
        change(in, "W23", s, l->raw, result, "8.3 names for the 9x setup engine");
    return result;
}

static void follow(Inf *in, Section *s, Line *l)
{
    Section *target;
    const char *name;
    size_t i;
    int kind = equal(l->key, "AddReg") ? ADDREG : OTHER;
    if (!*l->key)
        return;
    for (i = 0; i < l->count; ++i) {
        name = value(in, l->fields[i]);
        /* An AlsoInstall entry may name this INF's own section qualified
         * with the INF's file name; write that section too. */
        if (equal(l->key, "AlsoInstall") && strchr(name, '('))
            name = also_install_local(in, name);
        if (!name || !*name || !matching_section(in, name))
            continue;
        target = section(in, name);
        if (!target || target->model_declared || target == s)
            continue;
        enqueue(in, target, kind);
    }
}

/* W27: retain the low 12 bits of a decimal or 0x-prefixed flags field. */
static const char *copy_flags_9x(Inf *in, Section *s, Line *l, const char *text)
{
    Line edited = {0};
    const char *p, *out;
    unsigned base, digit, flags = 0;
    int changed = 0;
    char number[8];

    if (!text || l->count < 4 || InfConvTargets[in->run->os].nt)
        return text;
    if (text != l->raw) {
        edited.raw = text;
        if (!split(in, &edited))
            return NULL;
        l = &edited;
    }
    p = field(l, 3);
    base = starts(p, "0x") ? 16 : 10;
    if (base == 16)
        p += 2;
    if (!*p)
        return text;
    for (; *p; ++p) {
        int c = lower((unsigned char)*p);
        if (c >= '0' && c <= '9')
            digit = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f')
            digit = c - 'a' + 10;
        else
            return text;
        /* Mask as we go so even a value wider than unsigned long retains
         * its low bits on both the Windows and host builds. */
        flags = flags * base + digit;
        if (flags > 0xfff) {
            changed = 1;
            flags &= 0xfff;
        }
    }
    if (!changed)
        return text;
    sprintf(number, base == 16 ? "0x%x" : "%u", flags);
    out = field_replace(in, l, 3, number);
    if (out)
        change(in, "W27", s, text, out, "NT copy flags");
    return out;
}

static int compressed_vxd(const char *path)
{
    return ends(path, ".vx_") || ends(path, ".38_");
}

static const char *copy_list_line(Inf *in, Section *s, Line *l)
{
    const char *item = value(in, *field(l, 1) ? field(l, 1) : field(l, 0));
    const char *dest = value(in, field(l, 0)), *key, *text, *short_item;
    File *media;
    int sys = ends(dest, ".sys");
    source_file(in, item, &media);
    if (media)
        folder83(in->run, media->path);
    /* W23 on 9x: the destination and the source by their 8.3 names, the
     * file written under the source's; the selected copy found by it too. */
    text = fields83(in, l, 0, 1);
    if (text && text != l->raw) {
        short_item = short83(in->run, item);
        dest = short83(in->run, dest);
        if (media && short_item != item) {
            rename83(in, media, short_item);
            put(&in->mem, &in->requested, short_item, media);
        }
        change(in, "W23", s, l->raw, text, "8.3 names for the 9x setup engine");
    }
    if (media && is_compressed(media)) {
        int as = sys || ends(dest, ".dll") ? 1 : in->run->os == W95 &&
                                                 (ends(dest, ".vxd") || ends(dest, ".386")) ? 2 : 0;
        if (as & ~media->told) {
            media->told |= as;
            note(in->run, 1, as == 1 ? COMPRESSED : COMPRESSED_VXD, media->path);
        }
    }
    if (media && (sys || ends(dest, ".dll")) && !equal(dest, basename_of(media->path))) {
        if (!is_compressed(media) && media->image != 1)
            media->image = sys ? 1 : 2;
        key = slice(&in->run->mem, dest, strlen(dest));
        put(&in->run->mem, &in->run->modules, key, media);
    }
    return copy_flags_9x(in, s, l, text);
}

static Line *catalog_line(Inf *in, Section *s)
{
    Line *l = lookup(in, s, in->run->x64 ? "CatalogFile.NTamd64" : "CatalogFile.NTx86");
    if (!l)
        l = lookup(in, s, "CatalogFile.NT");
    return l ? l : lookup(in, s, "CatalogFile");
}

static int copy_named(Inf *in, const char *name, int top)
{
    const char *rel;
    File *existing;
    if (!top) {
        existing = get(&in->run->files, name);
        if (existing && !existing->from_io) {
            note(in->run, 1, "P9 converted INF takes precedence over a raw CopyINF: ", name);
            return 0;
        }
        return source_file(in, name, NULL);
    }
    rel = media_path(in, "", "", name);
    if (!rel || basename_of(rel) != rel) {
        note(in->run, 1, "P3 refused package name: ", name);
        return 0;
    }
    return copy_file(in, rel, 0, 0) != NULL;
}

static const char *version_line(Inf *in, Section *s, Line *l, Line *catalog)
{
    Run *r = in->run;
    const char *out = l->raw, *original;
    if (equal(l->key, "Signature")) {
        original = value(in, field(l, 0));
        if (!InfConvTargets[r->os].nt && !equal(original, "$CHICAGO$")) {
            out = "Signature = \"$CHICAGO$\"";
            change(in, "W1", s, l->raw, out, "9x INF signature");
        } else if (InfConvTargets[r->os].nt && equal(original, "$CHICAGO$")) {
            out = "Signature = \"$Windows NT$\"";
            change(in, "W2", s, l->raw, out, "NT INF signature");
        }
    } else if (equal(l->key, "PnpLockdown") && r->os < VISTA) {
        change(in, "W3", s, l->raw, NULL, "requires Vista");
        return NULL;
    } else if (starts(l->key, "CatalogFile") &&
               (equal(l->key, "CatalogFile") || l->key[11] == '.')) {
        if (!InfConvTargets[r->os].nt) {
            note(r, 0, "W18 catalog dropped: the 9x setup engine asks for it and checks no signature",
                 NULL);
            return NULL;
        }
        if (l != catalog) {
            change(in, "P4", s, l->raw, NULL, "catalog does not apply to target");
            return NULL;
        }
        copy_named(in, value(in, field(l, 0)), 1);
        note(r, 0, "W18 catalog no longer matches converted INF: ", value(in, field(l, 0)));
    }
    return out;
}

/* W20: the 9x setup engine takes each item of an install section once (the
 * Windows 95 DDK's DOCS/PROGUIDE/DEVINST.DOC: "Only one of each type of
 * item can be used in any one Install section. More than one section name
 * can be listed in an item, but each additional name must be preceded with
 * a comma."). The items that list sections are folded; UpdateCfgSys and
 * UpdateAutoBat name one section each, so a repeat is only reported. */
static const char *const install_lists[] = {
    "AddReg", "DelReg", "CopyFiles", "DelFiles", "RenFiles", "UpdateInis",
    "UpdateIniFields", "Ini2Reg", "LogConfig"
};
static const char *const install_single[] = { "UpdateCfgSys", "UpdateAutoBat" };

static int listed(const char *const *list, size_t n, const char *key)
{
    size_t i;
    for (i = 0; i < n; ++i)
        if (equal(key, list[i]))
            return 1;
    return 0;
}

/* A CopyFiles line of the group from FIRST names a single file (@file),
 * written so or through a string. */
static int group_names_file(Inf *in, Line *first)
{
    Line *l;
    size_t i;
    for (l = first; l; l = l->next)
        if (equal(l->key, first->key))
            for (i = 0; i < l->count; ++i)
                if (*copy_item(in, l->fields[i]) == '@')
                    return 1;
    return 0;
}

/* W20 on 9x targets: later lines of a list item in a section are folded
 * into its first line, names in order, empty ones left out, so the one
 * line the engine reads names every section. A CopyFiles group in which
 * any name is a single file (@file) is kept as written, in its order, and
 * reported once. */
static int merge_items(Inf *in, Section *s)
{
    Line *first, *l, **link;
    const char **fields;
    const char *before;
    size_t i, n;
    for (l = s->first; l; l = l->next)
        if (!split(in, l))
            return 0;
    for (first = s->first; first; first = first->next) {
        if (!listed(install_lists, COUNT(install_lists), first->key) &&
            !listed(install_single, COUNT(install_single), first->key))
            continue;
        for (l = first->next; l && !equal(l->key, first->key); l = l->next)
            ;
        if (!l)
            continue;
        for (link = &s->first; *link != first; link = &(*link)->next)
            if (equal((*link)->key, first->key))
                break;
        if (*link != first)
            continue;  /* not the first line of its item */
        if (listed(install_single, COUNT(install_single), first->key)) {
            note(in->run, 1, "W20 the 9x setup engine reads one line of this item; "
                 "the others are kept and not read: ", first->raw);
            continue;
        }
        if (equal(first->key, "CopyFiles") && group_names_file(in, first)) {
            note(in->run, 1, "W20 the 9x setup engine reads one CopyFiles line of a section; "
                 "lines with a single file (@file) are kept as written: ", s->name);
            continue;
        }
        for (link = &first->next; *link;) {
            l = *link;
            if (!equal(l->key, first->key)) {
                link = &l->next;
                continue;
            }
            fields = allocate(&in->mem, (first->count + l->count + 1) * sizeof(*fields));
            if (!fields)
                return 0;
            n = 0;
            for (i = 0; i < first->count; ++i)
                if (*value(in, first->fields[i]))
                    fields[n++] = first->fields[i];
            for (i = 0; i < l->count; ++i)
                if (*value(in, l->fields[i]))
                    fields[n++] = l->fields[i];
            before = l->raw;
            first->raw = with_fields(in, first->key, fields, n);
            first->fields = NULL;
            if (!first->raw || !split(in, first))
                return 0;
            change(in, "W20", s, before, first->raw, "one line of each item in a 9x install section");
            *link = l->next;
            if (s->last == &l->next)
                s->last = link;
        }
    }
    return 1;
}

/* W26: SETUPX needs three fields after the description. Keep the spelling
 * of the existing fields, including commas inside a quoted description. */
static const char *disk_name_9x(Inf *in, Section *s, Line *l)
{
    static const char commas[] = ",,,";
    const char *out;
    if (!split(in, l))
        return NULL;
    if (!*l->key || l->count >= 4)
        return l->raw;
    out = join(&in->mem, l->raw, l->count == 1 && !*field(l, 0) ? " " : "",
               &commas[l->count - 1]);
    if (out)
        change(in, "W26", s, l->raw, out, "the form the 9x setup engine installs from");
    return out;
}

static void rewrite(Inf *in, Section *s)
{
    Line *l, *catalog = NULL, *addreg = NULL, edited;
    Run *r = in->run;
    const char *text, *rule, *item;
    size_t i;
    if (s->kind == MODELS || s->kind == MANUFACTURER)
        return;
    if (s->kind == VERSION && InfConvTargets[r->os].nt)
        catalog = catalog_line(in, s);
    if (s->kind == OTHER && !InfConvTargets[r->os].nt && !merge_items(in, s))
        return;
    if (s->loader) {
        for (l = s->first; l; l = l->next) {
            if (!split(in, l))
                return;
            if (equal(l->key, "AddReg"))
                addreg = l;
        }
    }
    for (l = s->first; l && !in->mem.failed; l = l->next) {
        in->current = l;
        if (s->kind == SOURCES && !InfConvTargets[r->os].nt &&
            (s == in->sources[0] || s == in->sources[1])) {
            /* W23 on 9x: each source file listed by its 8.3 name. */
            const char *key, *short_name;
            if (!split(in, l))
                break;
            /* Only a name a shipped line was given (convert writes these
             * sections again once the copy lists have been read). */
            key = value(in, *l->key ? l->key : field(l, 0));
            short_name = get(&r->short83, key) ? short83(r, key) : key;
            text = l->raw;
            if (*l->key && short_name != key)
                text = with_fields(in, short_name, l->fields, l->count);
            else if (!*l->key && short_name != key)
                text = fields83(in, l, 0, 0);
            if (text != l->raw)
                change(in, "W23", s, l->raw, text, "8.3 names for the 9x setup engine");
            if (text)
                out_line(in, s, text);
            continue;
        }
        if (s->kind == STRINGS || s->kind == SOURCES) {
            text = l->raw;
            if (s->kind == STRINGS)
                text = dir_tokens(in, s, text);
            else if (!InfConvTargets[r->os].nt && (s == in->names[0] || s == in->names[1]))
                text = disk_name_9x(in, s, l);
            if (text)
                out_line(in, s, text);
            continue;
        }
        if (!split(in, l))
            break;
        rule = drop_rule(in, s, l);
        if (rule) {
            change(in, rule, s, l->raw, NULL, equal(rule, "W11") ?
                   "keyword unknown to Windows before Vista" : "target setup route");
            continue;
        }
        text = l->raw;
        switch (s->kind) {
        case VERSION:
            text = version_line(in, s, l, catalog);
            break;
        case CONTROL:
            text = control_line(in, s, l);
            break;
        case DESTINATIONS:
            text = directory_line(in, s, l);
            break;
        case ADDREG:
            text = registry_line(in, s, l);
            if (r->os < VISTA)
                text = coinstaller_reg(in, s, l, text);
            break;
        case COPYLIST:
            text = copy_list_line(in, s, l);
            break;
        default:
            if (r->os == W95 && s->media95 && equal(l->key, "AlsoInstall"))
                text = also_install_95(in, s, l);
            else if (equal(l->key, "Include") || equal(l->key, "Needs"))
                text = include_line(in, s, l, equal(l->key, "Needs"));
            else if (equal(l->key, "CopyFiles"))
                text = copyfiles_line(in, s, l);
            else if (equal(l->key, "CopyINF")) {
                for (i = 0; i < l->count; ++i) {
                    item = value(in, field(l, i));
                    if (copy_named(in, item, 0))
                        note(r, 0, "P3 CopyINF copied unchanged: ", item);
                }
            } else if (r->os < VISTA && (equal(l->key, "UmdfService") ||
                                       equal(l->key, "UmdfLibraryVersion"))) {
                note(r, 1, "W15 UMDF not served: ", l->raw);
            }
            if (text && !equal(l->key, "CopyFiles") && !equal(l->key, "Include") &&
                !equal(l->key, "CopyINF")) {
                if (text != l->raw) {
                    memset(&edited, 0, sizeof(edited));
                    edited.raw = text;
                    if (split(in, &edited))
                        follow(in, s, &edited);
                } else {
                    follow(in, s, l);
                }
            }
            break;
        }
        if (text)
            text = dir_tokens(in, s, text);
        if (text && l == addreg) {
            later(in, r->os == W95 ? "W9a" : "W9", s, text,
                  join(&in->mem, text, ",", s->loader), "9x loader registration");
            out_loader(in, s, text, ",");
        } else if (text) {
            out_line(in, s, text);
        }
    }
    if (s->loader && !addreg) {
        later(in, r->os == W95 ? "W9a" : "W9", s, NULL,
              join(&in->mem, "AddReg", " = ", s->loader), "9x loader registration");
        out_loader(in, s, "AddReg", " = ");
    }
}


static int ansi_text(Inf *in, Buffer *out, const char *text, int *loss)
{
    const InfConvIO *io = in->run->io;
    size_t n = strlen(text), len = 0, bytes;
    unsigned short *wide;
    unsigned long ch;
    const char *p;
    char *buf;
    int ok;
    *loss = 0;
    if (n > (size_t)-1 / sizeof(*wide))
        return 0;
    wide = malloc((n ? n : 1) * sizeof(*wide));
    if (!wide)
        return 0;
    for (p = text; *p;) {
        ch = utf8_get(&p);
        if (ch >= 0x10000) {
            ch -= 0x10000;
            wide[len++] = (unsigned short)(0xd800 + (ch >> 10));
            ch = 0xdc00 + (ch & 1023);
        }
        wide[len++] = (unsigned short)ch;
    }
    if (!io->ansi) {
        /* Windows-1252, the counterpart of decode's default. */
        for (bytes = 0; bytes < len; ++bytes) {
            unsigned c = wide[bytes], j;
            if ((c >= 0x80 && c < 0xa0) || c > 0xff) {
                for (j = 0; j < COUNT(cp1252) && cp1252[j] != c; ++j)
                    ;
                if (j < COUNT(cp1252)) {
                    c = 0x80 + j;
                } else {
                    c = '?';
                    *loss = 1;
                }
            }
            if (out) {
                char byte = (char)c;
                append(out, &byte, 1);
            }
        }
        free(wide);
        return !out || !out->failed;
    }
    ok = io->ansi(io->context, wide, len, NULL, 0, &bytes, loss);
    if (ok && out) {
        buf = malloc(bytes ? bytes : 1);
        if (!buf) {
            ok = 0;
        } else {
            ok = io->ansi(io->context, wide, len, buf, bytes, &bytes, loss);
            if (ok)
                append(out, buf, bytes);
            free(buf);
        }
    }
    free(wide);
    return ok && (!out || !out->failed);
}

static void utf16_text(Buffer *out, const char *text)
{
    unsigned long ch;
    unsigned short hi;
    char bytes[4];
    while (*text) {
        ch = utf8_get(&text);
        if (ch >= 0x10000) {
            ch -= 0x10000;
            hi = (unsigned short)(0xd800 + (ch >> 10));
            bytes[0] = (char)hi;
            bytes[1] = (char)(hi >> 8);
            ch = 0xdc00 + (ch & 1023);
            bytes[2] = (char)ch;
            bytes[3] = (char)(ch >> 8);
            append(out, bytes, 4);
        } else {
            bytes[0] = (char)ch;
            bytes[1] = (char)(ch >> 8);
            append(out, bytes, 2);
        }
    }
}

/* A [Strings.<language>] section: its language ID, else -1. */
static long language_of(const Section *s)
{
    const char *suffix = starts(s->name, "Strings.");
    long id = 0;
    int i, c;
    if (!suffix || strlen(suffix) != 4)
        return -1;
    /* Exactly four hexadecimal digits: no sign, no 0x. */
    for (i = 0; i < 4; ++i) {
        c = lower((unsigned char)suffix[i]);
        if (c >= '0' && c <= '9')
            id = id * 16 + (c - '0');
        else if (c >= 'a' && c <= 'f')
            id = id * 16 + (c - 'a' + 10);
        else
            return -1;
    }
    return id;
}

/* With /unicode: the language section the running system would read. */
static Section *localized_strings(Inf *in, unsigned lang)
{
    Section *s;
    long id;
    lang &= 0xffff;
    for (s = in->first; s; s = s->next)
        if (language_of(s) == (long)lang)
            return s;
    for (s = in->first; s; s = s->next)
        if ((id = language_of(s)) >= 0 && (id & 0x3ff) == (long)(lang & 0x3ff))
            return s;
    return NULL;
}

/* W17, plain ASCII: the neutral [Strings], else English (0409, then any
 * 09 language), else the first language section, written as [Strings]. */
static Section *ascii_strings(Inf *in)
{
    Section *s, *chosen = NULL;
    long id;
    if (in->strings)
        return in->strings;
    for (s = in->first; s; s = s->next) {
        id = language_of(s);
        if (id < 0)
            continue;
        if (id == 0x409) {
            chosen = s;
            break;
        }
        if (!chosen || ((id & 0x3ff) == 9 && (language_of(chosen) & 0x3ff) != 9))
            chosen = s;
    }
    if (chosen) {
        chosen->output = "Strings";
        note(in->run, 0, "W17 language strings written as [Strings]: ", chosen->name);
    }
    return chosen;
}

static int render(Inf *in, Buffer *out)
{
    Section *s;
    Buffer b = {0};
    const InfConvTarget *t = &InfConvTargets[in->run->os];
    int ok = 1;
    add(&b, "; Converted by " TOOL " for ");
    add(&b, t->name);
    add(&b, in->run->x64 ? " x64" : " x86");
    line(&b, "; see INFCONV.TXT.");
    in->current = NULL;
    for (s = in->first; s && !b.failed; s = s->next) {
        if (!s->used || !s->output)
            continue;
        if (s->rewrite.failed) {
            ok = 0;
            break;
        }
        add(&b, "\r\n[");
        if (in->run->unicode)
            add(&b, s->output);
        else
            ascii_form(in, s->output, &b, s->output, 0);
        line(&b, "]");
        if (s->rewrite.n)
            append(&b, s->rewrite.s, s->rewrite.n);
    }
    if (b.failed || !ok) {
        ok = 0;
    } else if (in->run->unicode) {
        append(out, "\xff\xfe", 2);
        utf16_text(out, b.s);
    } else {
        append(out, b.s, b.n);
    }
    free(b.s);
    return ok && !out->failed;
}

/* S9: 1 when text names %key%, without regard to case. */
static int names_token(const char *text, size_t n, const char *key, size_t k)
{
    size_t i, j;
    if (!k || n < k + 2)
        return 0;
    for (i = 0; i + k + 2 <= n; ++i) {
        if (text[i] != '%' || text[i + k + 1] != '%')
            continue;
        for (j = 0; j < k && lower((unsigned char)text[i + 1 + j]) ==
                             lower((unsigned char)key[j]); ++j)
            ;
        if (j == k)
            return 1;
    }
    return 0;
}

typedef struct {
    Section *s;
    const char *start, *key;
    size_t n, k;
    int keep;
} Written;

/* S9: the lines a section's rewrite holds, each with its key (the text
 * before the first '=', blanks and quotes taken off). */
static size_t written_lines(Section *s, Written *w)
{
    const char *p = s->rewrite.s, *end = p ? p + s->rewrite.n : p, *eol, *key, *stop;
    size_t count = 0;
    while (p && p < end) {
        eol = p;
        while (eol < end && *eol != '\n')
            ++eol;
        if (w) {
            w[count].s = s;
            w[count].start = p;
            w[count].n = (size_t)(eol < end ? eol + 1 - p : eol - p);
            key = p;
            stop = p;
            while (stop < eol && *stop != '=')
                ++stop;
            if (stop == eol)
                stop = p;
            while (key < stop && (whitespace(*key) || *key == '"'))
                ++key;
            while (stop > key && (whitespace(stop[-1]) || stop[-1] == '"'))
                --stop;
            w[count].key = key;
            w[count].k = (size_t)(stop - key);
            w[count].keep = 0;
        }
        ++count;
        p = eol < end ? eol + 1 : end;
    }
    return count;
}

/* W19 and W20 on 9x are decided on the converted INF as SETUPX reads it,
 * after every other rule (W5, W6, the directory tokens, W17, W9's loader
 * reference): the written text is parsed again as an INF is (logical lines
 * with backslash continuations, comments, quotes, %% and the strings of its
 * own [Strings]), the added names are given against every name read there
 * and in the INF given, the long item lines are cut and joined on that
 * reading, the text is patched, and the result is read once more. */

typedef struct Edit Edit;
struct Edit {
    Edit *next;
    size_t at, end;
    const char *text;
};

/* An added section: its name, where the converted INF is to name it (a
 * field of lines with key KEY in section WHERE, and, with DEST, the key of
 * one [DestinationDirs] line), how many times it is to (refs) and does
 * there (seen), how many headers it has, and whether it is named anywhere
 * else (stray). */
typedef struct {
    const char *name, *where, *key;
    unsigned long refs, seen, headers;
    int dest, stray;
} Added;

/* TEXT (N bytes) parsed into E, its strings its own [Strings]. */
static int parse_written(Inf *in, Inf *e, const char *text, size_t n)
{
    char *copy;
    memset(e, 0, sizeof(*e));
    e->run = in->run;
    e->inf = in->inf;
    e->quiet = 1;
    e->last = &e->first;
    e->tail = &e->queue;
    e->later_last = &e->later;
    e->expansion_limit = n;
    copy = slice(&e->mem, text ? text : "", n);
    if (!copy || !parse(e, copy))
        return 0;
    e->strings = section(e, "Strings");
    return name_lists(e) && !e->mem.failed;
}

/* The header name render writes for OUTPUT, as the parse reads it. */
static const char *header_name(Inf *in, const char *output)
{
    char *written = (char *)ascii_name(in, output);
    return written ? trim(written) : NULL;
}

/* An edit of the written text: AT to END replaced by TEXT, kept in order. */
static int edit_text(Inf *e, Edit **list, size_t at, size_t end, const char *text)
{
    Edit *edit = allocate(&e->mem, sizeof(*edit)), **link;
    if (!edit || !text)
        return 0;
    edit->at = at;
    edit->end = end;
    edit->text = text;
    for (link = list; *link && (*link)->at <= at; link = &(*link)->next)
        ;
    edit->next = *link;
    *link = edit;
    return 1;
}

static int apply_edits(Buffer *out, const Edit *edit, const Buffer *tail)
{
    Buffer b = {0};
    size_t at = 0;
    for (; edit; edit = edit->next) {
        if (edit->at < at || edit->end < edit->at || edit->end > out->n) {
            free(b.s);
            return 0;
        }
        append(&b, out->s + at, edit->at - at);
        add(&b, edit->text);
        at = edit->end;
    }
    append(&b, out->s + at, out->n - at);
    if (tail->n)
        append(&b, tail->s, tail->n);
    if (b.failed) {
        free(b.s);
        return 0;
    }
    free(out->s);
    *out = b;
    return 1;
}

/* P (N bytes) with each loader mark replaced by its name, counted in USES. */
static int unmark(Inf *in, Buffer *b, const char *p, size_t n, const char *const *names,
                  unsigned long *uses)
{
    const char *end = p + n, *q, *digits;
    size_t i;
    while (p < end) {
        for (q = p; q < end && (unsigned char)*q != MARK; ++q)
            ;
        append(b, p, (size_t)(q - p));
        if (q == end)
            break;
        for (i = 0, digits = ++q; q < end && *q >= '0' && *q <= '9' && i < in->marks; ++q)
            i = i * 10 + (size_t)(*q - '0');
        if (q == end || q == digits || (unsigned char)*q != MARK || i >= in->marks || !names[i])
            return 0;
        add(b, names[i]);
        if (uses)
            ++uses[i];
        p = q + 1;
    }
    return !b->failed;
}

static const char *unmark_text(Inf *in, const char *text, const char *const *names)
{
    Buffer b = {0};
    const char *result = NULL;
    if (!text)
        return NULL;
    if (unmark(in, &b, text, strlen(text), names, NULL))
        result = slice(&in->mem, b.s ? b.s : "", b.n);
    free(b.s);
    return result;
}

/* The [DestinationDirs] line whose key SETUPX reads as LIST. */
static Line *folder_line(Inf *e, const char *list)
{
    Section *dirs = section(e, "DestinationDirs");
    Line *d;
    for (d = dirs ? dirs->first : NULL; d; d = d->next)
        if (split(e, d) && *d->key && equal(value(e, d->key), list))
            return d;
    return NULL;
}

/* M1: two [DestinationDirs] values name one folder as SETUPX reads them:
 * the directory ID as a decimal number (else as text), and the subdirectory with
 * its quotes taken off and its strings resolved, spaces inside it kept,
 * without regard to case. No value (the engine's own default) is one folder
 * only with another missing value. */
static int same_folder(Inf *e, Line *a, Line *b)
{
    const char *x, *y;
    char *x_end, *y_end;
    unsigned long nx, ny;
    if (!a || !b)
        return a == b;
    x = value(e, field(a, 0));
    y = value(e, field(b, 0));
    nx = strtoul(x, &x_end, 10);
    ny = strtoul(y, &y_end, 10);
    if (*x && *y && !*x_end && !*y_end ? nx != ny : !equal(x, y))
        return 0;
    return equal(value(e, field(a, 1)), value(e, field(b, 1)));
}

/* Every name the INF given and the written text E have, reserved once. */
static int reserve_written(Inf *in, Inf *e, int *done)
{
    if (*done)
        return 1;
    if (!in->reserved_ready) {
        if (!reserve_lines(in, in))
            return 0;
        in->reserved_ready = 1;
    }
    if (!reserve_lines(in, e))
        return 0;
    *done = 1;
    return 1;
}

static int add_name(Inf *in, Map *added, const char *name, unsigned long refs,
                    const char *where, const char *key)
{
    Added *a = allocate(&in->mem, sizeof(*a));
    if (!a || !name || !where || !key)
        return 0;
    memset(a, 0, sizeof(*a));
    a->name = name;
    a->refs = refs;
    /* Kept past the parse they may come from. */
    a->where = slice(&in->mem, where, strlen(where));
    a->key = slice(&in->mem, key, strlen(key));
    return a->where && a->key && put(&in->mem, added, name, a);
}

/* W20 on 9x: the item line L of install section T, longer than
 * INF_LINE_9X as written in TEXT (the loader name included), is written
 * plainly where that fits; else it keeps the names that fit and the
 * sections of the rest are joined, their written lines in order, into one
 * added section whose name follows them, and the names of sections the
 * conversion added (W9's loader section) after it, so that they stay on
 * the line. AddReg and DelReg sections are
 * joined so; CopyFiles lists only when every list of the line goes to one
 * folder, which the added list takes. Left as written, and reported:
 * another item, a CopyFiles line with a single file (@file) or lists for
 * different folders, and a line naming a section the INF does not have. */
static int long_item(Inf *in, Inf *e, Section *t, Line *l, const char *text, Edit **edits,
                     Buffer *tail, Map *added, int *reserved)
{
    const char **fields, **names, **pinned, *name, *joined, *line_text;
    Line *folder, *first_folder = NULL, *own, *from, *last;
    Section *part, *dirs;
    size_t n = l->count, keep, i, count = 0, pins = 0;
    int copylist = equal(l->key, "CopyFiles"), any_own = 0, seen = 0;
    if (!equal(l->key, "AddReg") && !equal(l->key, "DelReg") && !copylist) {
        note(in->run, 1, "W20 item line longer than the 9x setup engine reads (250 characters); "
             "kept as written: ", l->raw);
        return 1;
    }
    fields = allocate(&e->mem, (n + 1) * sizeof(*fields));
    names = allocate(&e->mem, n * sizeof(*names));
    pinned = allocate(&e->mem, n * sizeof(*pinned));
    if (!fields || !names || !pinned)
        return 0;
    for (i = 0; i < n; ++i) {
        name = value(e, l->fields[i]);
        if (*name && get(added, name)) {
            pinned[pins++] = l->fields[i];
            continue;
        }
        names[count++] = l->fields[i];
        if (copylist && *name == '@') {
            note(in->run, 1, "W20 CopyFiles line longer than the 9x setup engine reads "
                 "(250 characters) with a single file; kept as written: ", t->name);
            return 1;
        }
        if (!*name)
            continue;
        if (!section(e, name)) {
            note(in->run, 1, "W20 long item line naming a section the INF does not have; "
                 "kept as written: ", name);
            return 1;
        }
        if (!copylist)
            continue;
        own = folder_line(e, name);
        folder = own ? own : folder_line(e, "DefaultDestDir");
        any_own |= own != NULL;
        if (!seen) {
            first_folder = folder;
            seen = 1;
        } else if (!same_folder(e, first_folder, folder)) {
            note(in->run, 1, "W20 CopyFiles line longer than the 9x setup engine reads "
                 "(250 characters) naming lists for different folders; kept as written: ",
                 t->name);
            return 1;
        }
    }
    /* Every name may fit once the line is written plainly. */
    line_text = with_fields(e, l->key, l->fields, n);
    if (!line_text)
        return 0;
    if (strlen(line_text) <= INF_LINE_9X) {
        change(in, "W20", t, l->raw, line_text, "a line the 9x setup engine reads whole");
        return edit_text(e, edits, l->at, l->end, line_text);
    }
    if (!reserve_written(in, e, reserved))
        return 0;
    joined = added_name(in, t->name, copylist ? ".INFCONV.Copy" : ".INFCONV.Add");
    if (!joined)
        return 0;
    /* The names that fit, the added section's own name after them. */
    for (keep = 0; keep < count; ++keep) {
        memcpy(fields, names, (keep + 1) * sizeof(*fields));
        fields[keep + 1] = joined;
        memcpy(fields + keep + 2, pinned, pins * sizeof(*fields));
        line_text = with_fields(e, l->key, fields, keep + 2 + pins);
        if (!line_text)
            return 0;
        if (strlen(line_text) > INF_LINE_9X)
            break;
    }
    add(tail, "\r\n[");
    add(tail, joined);
    line(tail, "]");
    for (i = keep; i < count; ++i) {
        name = value(e, names[i]);
        part = *name ? section(e, name) : NULL;
        for (from = part ? part->first : NULL; from; from = from->next) {
            append(tail, text + from->at, from->end - from->at);
            add(tail, "\r\n");
        }
    }
    if (!add_name(in, added, joined, 1, t->name, l->key))
        return 0;
    if (copylist && any_own && first_folder) {
        /* The added list's folder: the first list's value, as written. */
        dirs = section(e, "DestinationDirs");
        for (last = dirs ? dirs->first : NULL; last && last->next; last = last->next)
            ;
        line_text = last ? with_fields(e, joined, first_folder->fields, first_folder->count) : NULL;
        if (!line_text || !edit_text(e, edits, last->end, last->end, join(&e->mem, "\r\n", "", line_text)))
            return 0;
        change(in, "W20", dirs, NULL, line_text, "the joined file list's folder");
        ((Added *)get(added, joined))->dest = 1;
        ++((Added *)get(added, joined))->refs;
    }
    memcpy(fields, names, keep * sizeof(*fields));
    fields[keep] = joined;
    memcpy(fields + keep + 1, pinned, pins * sizeof(*fields));
    line_text = with_fields(e, l->key, fields, keep + 1 + pins);
    if (!line_text)
        return 0;
    change(in, "W20", t, l->raw, line_text, "a line the 9x setup engine reads whole, the rest joined");
    return edit_text(e, edits, l->at, l->end, line_text);
}

/* TEXT, a key (KEY_ITSELF) or a field of line L of section T as read:
 * an added name counts where the conversion put it, else it is stray. */
static void count_name(Inf *e, Map *added, const Section *t, const Line *l, const char *text,
                       int key_itself)
{
    const char *v = value(e, text);
    Added *a = get(added, v);
    if (a) {
        if (key_itself ? a->dest && equal(t->name, "DestinationDirs") :
                         equal(t->name, a->where) && equal(l->key, a->key))
            ++a->seen;
        else
            a->stray = 1;
    }
    if (*v == '@' && (a = get(added, v + 1)) != NULL)
        a->stray = 1;
}

/* Counts, in one pass over TEXT (N bytes), the header lines that name each
 * added section, as the parse reads a header (spaces around taken off,
 * without regard to case). */
static int count_headers(Inf *e, const char *text, size_t n, Map *added)
{
    const char *p = text, *end = text + n, *eol, *a, *b;
    Added *found;
    char *name;
    while (p < end) {
        for (eol = p; eol < end && *eol != '\r' && *eol != '\n'; ++eol)
            ;
        for (a = p; a < eol && whitespace(*a); ++a)
            ;
        for (b = eol; b > a && whitespace(b[-1]); --b)
            ;
        if (b - a >= 2 && *a == '[' && b[-1] == ']') {
            for (++a, --b; a < b && whitespace(*a); ++a)
                ;
            while (b > a && whitespace(b[-1]))
                --b;
            name = slice(&e->mem, a, (size_t)(b - a));
            if (!name)
                return 0;
            found = get(added, name);
            if (found)
                ++found->headers;
        }
        p = eol;
        while (p < end && (*p == '\r' || *p == '\n'))
            ++p;
    }
    return 1;
}

/* S9: with devices chosen, the [Strings] entries (and with /unicode the
 * language sections' entries) that no written line names, directly or
 * through a kept string, and the DestinationDirs entries of sections not
 * written, are left out, so that the INF holds what the chosen devices
 * reach. 0 when out of memory. */
static int prune(Inf *in)
{
    Run *r = in->run;
    Section *s, *named;
    Written *w;
    size_t count = 0, i, j, dropped = 0, directories = 0;
    int changed;
    char number[24];
    for (s = in->first; s; s = s->next)
        if (s->used && s->output && (s->kind == STRINGS || s->kind == DESTINATIONS))
            count += written_lines(s, NULL);
    if (!count)
        return 1;
    w = allocate(&in->mem, count * sizeof(*w));
    if (!w)
        return 0;
    count = 0;
    for (s = in->first; s; s = s->next)
        if (s->used && s->output && (s->kind == STRINGS || s->kind == DESTINATIONS))
            count += written_lines(s, w + count);
    /* First the DestinationDirs rows kept; then the strings the written
     * lines name, those rows among them but not the rows left out; then
     * the strings kept strings name. */
    for (i = 0; i < count; ++i) {
        if (w[i].s->kind == DESTINATIONS) {
            char *key = slice(&in->mem, w[i].key, w[i].k);
            if (!key)
                return 0;
            named = section(in, key);
            w[i].keep = !w[i].k || equal(key, "DefaultDestDir") || !named ||
                        (named->used && named->output);
        }
    }
    for (i = 0; i < count; ++i) {
        if (w[i].s->kind != STRINGS)
            continue;
        for (s = in->first; s && !w[i].keep; s = s->next)
            if (s->used && s->output && s->kind != STRINGS && s->kind != DESTINATIONS &&
                s->rewrite.s)
                w[i].keep = names_token(s->rewrite.s, s->rewrite.n, w[i].key, w[i].k);
        for (j = 0; j < count && !w[i].keep; ++j)
            if (w[j].s->kind == DESTINATIONS && w[j].keep)
                w[i].keep = names_token(w[j].start, w[j].n, w[i].key, w[i].k);
    }
    do {
        changed = 0;
        for (i = 0; i < count; ++i) {
            if (!w[i].keep || w[i].s->kind != STRINGS)
                continue;
            for (j = 0; j < count; ++j)
                if (!w[j].keep && w[j].s->kind == STRINGS &&
                    names_token(w[i].start, w[i].n, w[j].key, w[j].k))
                    w[j].keep = changed = 1;
        }
    } while (changed);
    for (s = in->first; s; s = s->next) {
        Buffer kept = {0};
        if (!s->used || !s->output || (s->kind != STRINGS && s->kind != DESTINATIONS))
            continue;
        for (i = 0; i < count; ++i) {
            if (w[i].s != s)
                continue;
            if (w[i].keep) {
                append(&kept, w[i].start, w[i].n);
                continue;
            }
            if (s->kind == STRINGS)
                ++dropped;
            else
                ++directories;
            {
                char *text = slice(&in->mem, w[i].start, w[i].n);
                size_t t = text ? strlen(text) : 0;
                while (t && (text[t - 1] == '\r' || text[t - 1] == '\n'))
                    text[--t] = 0;
                logv(r, "rule", "S9 ", in->inf, " [", s->name, "] ", text ? text : "",
                     " -> dropped | no written line names it", (char *)NULL);
            }
        }
        if (kept.failed) {
            free(kept.s);
            return 0;
        }
        free(s->rewrite.s);
        s->rewrite = kept;
    }
    sprintf(number, "%lu", (unsigned long)dropped);
    note(r, 0, "S9 strings left out, no kept line names them: ", number);
    sprintf(number, "%lu", (unsigned long)directories);
    note(r, 0, "S9 DestinationDirs entries left out, their sections not written: ", number);
    return 1;
}

/* A section-list operand, in a field whose meaning is a local section
 * name. Other fields can hold filenames, hardware IDs or registry data. */
static int section_operand(const Section *s, const Line *l, size_t i)
{
    if (s->kind == MODELS || s->kind == MANUFACTURER)
        return i == 0 && *l->key;
    if (s->kind != OTHER || !s->used)
        return 0;
    if (equal(l->key, "AddService"))
        return i == 2 || i == 3;
    if (equal(l->key, "AddInterface"))
        return i == 2;
    if (equal(l->key, "UmdfService"))
        return i == 1;
    return equal(l->key, "Needs") || equal(l->key, "AlsoInstall") || equal(l->key, "RegisterDlls") ||
           equal(l->key, "UnregisterDlls") ||
           listed(install_lists, COUNT(install_lists), l->key) ||
           listed(install_single, COUNT(install_single), l->key);
}

static Section *written_section(Inf *in, Inf *e, const Section *s)
{
    const char *name = header_name(in, s->output);
    return name ? section(e, name) : NULL;
}

/* A .Win install and its retained siblings keep their suffixes, since
 * setup derives those names from the install named in the model row. */
static int name_install_9x(Inf *in, Inf *e, Section *s, Section *t)
{
    const char *suffix = ends(t->name, ".Win") ? ".Win" : "";
    const char *base = t->name, *candidate, *name;
    Section *child, *part;
    int long_name = strlen(t->name) > SECTION_NAME_9X, taken;
    if (*suffix)
        base = slice(&in->mem, base, strlen(base) - strlen(suffix));
    if (!base)
        return 0;
    for (child = in->first; child; child = child->next)
        if (child->install_parent == s && child->output &&
            (part = written_section(in, e, child)) != NULL &&
            strlen(part->name) > SECTION_NAME_9X)
            long_name = 1;
    if (!long_name)
        return !in->mem.failed;
    candidate = base;
    do {
        candidate = added_name(in, candidate, ".INFCONV.Install");
        if (!candidate)
            return 0;
        name = join(&in->mem, candidate, "", suffix);
        if (!name)
            return 0;
        taken = *suffix && get(&in->reserved, name) != NULL;
        for (child = in->first; child && !taken; child = child->next) {
            if (child->install_parent != s)
                continue;
            name = join(&in->mem, candidate, suffix, child->install_suffix);
            if (!name)
                return 0;
            taken = get(&in->reserved, name) != NULL;
        }
    } while (taken);
    t->output = join(&in->mem, candidate, "", suffix);
    if (!t->output || !reserve(in, t->output))
        return 0;
    for (child = in->first; child; child = child->next) {
        if (child->install_parent != s || !child->output ||
            (part = written_section(in, e, child)) == NULL)
            continue;
        part->output = join(&in->mem, t->output, "", child->install_suffix);
        if (!part->output || !reserve(in, part->output))
            return 0;
    }
    return !in->mem.failed;
}

static Section *operand_section(Inf *e, const Section *s, const Line *l, const char *name)
{
    if (equal(l->key, "CopyFiles") && *name == '@')
        return NULL;
    if (s->kind == MODELS)
        return install_section(e, name);
    if (equal(l->key, "AlsoInstall") && (name = also_install_local(e, name)) == NULL)
        return NULL;
    return section(e, name);
}

static int may_drop_list(const Section *s, const Line *l, const Section *target)
{
    return s->kind == OTHER && s->used &&
           ((equal(l->key, "AddReg") && target->kind == ADDREG) ||
            (equal(l->key, "CopyFiles") && target->kind == COPYLIST));
}

static int empty_list(const Section *s)
{
    return (s->kind == ADDREG || s->kind == COPYLIST) && !s->first && !s->keep_empty;
}

static size_t past_line(const Buffer *out, size_t end)
{
    if (end < out->n && out->s[end] == '\r')
        ++end;
    if (end < out->n && out->s[end] == '\n')
        ++end;
    return end;
}

static int rewrite_written_9x(Inf *in, Inf *e, Buffer *out, Map *renamed, int *reserved)
{
    Buffer tail = {0};
    Edit *edits = NULL;
    Section *s, *t, *target;
    Line *l;
    const char **fields, *key, *name, *text;
    size_t i, n, end;
    int changed, prune_empty = in->run->os == W98SE || in->run->os == ME;
    for (s = in->first; s; s = s->next) {
        if (!s->used || !s->output || !(t = written_section(in, e, s)))
            continue;
        t->kind = s->kind;
        t->used = 1;
        if (s->install_role &&
            (!reserve_written(in, e, reserved) || !name_install_9x(in, e, s, t)))
            return 0;
    }
    if (prune_empty) {
        for (t = e->first; t; t = t->next)
            for (l = t->first; l; l = l->next) {
                if (!split(e, l))
                    return 0;
                for (i = 0; i < l->count; ++i) {
                    if (!section_operand(t, l, i))
                        continue;
                    target = operand_section(e, t, l, value(e, l->fields[i]));
                    if (target && !may_drop_list(t, l, target))
                        target->keep_empty = 1;
                }
            }
    }
    for (t = e->first; t; t = t->next) {
        if (prune_empty && empty_list(t)) {
            change(in, "W22", t, t->name, NULL, "empty local install list");
            if (!edit_text(e, &edits, t->header_at, past_line(out, t->header_end), ""))
                return 0;
            continue;
        }
        if (t->output == t->name && strlen(t->name) > SECTION_NAME_9X) {
            if (!reserve_written(in, e, reserved))
                return 0;
            t->output = added_name(in, t->name, ".INFCONV.Section");
        }
        if (!t->output)
            return 0;
        if (t->output != t->name) {
            if (t->headers != 1) {
                in->run->refusal = join(&in->run->mem, "W19 cannot rename an ambiguous written section: ",
                                        t->name, "; nothing is written.\r\n");
                return 0;
            }
            name = slice(&in->mem, t->name, strlen(t->name));
            if (!name || !put(&in->mem, renamed, name, (void *)t->output))
                return 0;
            text = join(&e->mem, "[", t->output, "]");
            if (!edit_text(e, &edits, t->header_at, t->header_end, text))
                return 0;
            change(in, "W19", t, t->name, t->output, "short 9x section name");
        }
    }
    for (t = e->first; t; t = t->next) {
        for (l = t->first; l; l = l->next) {
            if (!split(e, l))
                return 0;
            key = l->key;
            if (t->kind == DESTINATIONS && *key) {
                name = value(e, key);
                if (equal(name, "DefaultDestDir"))
                    continue;
                target = section(e, name);
                if (prune_empty && target && empty_list(target)) {
                    if (!edit_text(e, &edits, l->at, past_line(out, l->end), ""))
                        return 0;
                    continue;
                }
                if (target && target->output != target->name)
                    key = target->output;
            }
            n = 0;
            changed = key != l->key;
            if (!changed && !section_operand(t, l, 0) &&
                !section_operand(t, l, 1) && !section_operand(t, l, 2))
                continue;
            fields = allocate(&e->mem, l->count * sizeof(*fields));
            if (!fields)
                return 0;
            for (i = 0; i < l->count; ++i) {
                name = l->fields[i];
                if (section_operand(t, l, i) &&
                    (target = operand_section(e, t, l, value(e, name))) != NULL) {
                    if (prune_empty && empty_list(target) && may_drop_list(t, l, target)) {
                        changed = 1;
                        continue;
                    }
                    if (target->output != target->name) {
                        if (t->kind == MODELS && !equal(value(e, name), target->name) &&
                            ends(target->name, ".Win"))
                            name = slice(&e->mem, target->output, strlen(target->output) - 4);
                        else if (equal(l->key, "AlsoInstall") && strchr(value(e, name), '('))
                            /* The qualified form keeps the INF it names. */
                            name = join(&e->mem, target->output, "", strchr(value(e, name), '('));
                        else
                            name = target->output;
                        if (!name)
                            return 0;
                        changed = 1;
                    }
                }
                fields[n++] = name;
            }
            if (!changed)
                continue;
            end = n ? l->end : past_line(out, l->end);
            text = n ? with_fields(e, key, fields, n) : "";
            if (!edit_text(e, &edits, l->at, end, text))
                return 0;
        }
    }
    return !e->mem.failed && !in->mem.failed && (!edits || apply_edits(out, edits, &tail));
}
/* Resolve loader marks and SETUPX section and line limits on the written INF. */
static int settle_9x(Inf *in, Buffer *out)
{
    Run *r = in->run;
    Inf e;
    Buffer text = {0}, tail = {0};
    Map added = {0}, renamed = {0};
    Section *s, *t;
    Line *l;
    Edit *edits = NULL;
    const char **names = NULL, *header, *install;
    unsigned long *uses = NULL;
    struct Later *k;
    size_t i;
    int ok = 0, reserved = 0;
    memset(&e, 0, sizeof(e));
    if (in->marks) {
        /* W9: each loader section is named clear of every name the INF given
         * and the written text have; the sections are written at the end. */
        names = allocate(&in->mem, in->marks * sizeof(*names));
        uses = allocate(&in->mem, in->marks * sizeof(*uses));
        if (!names || !uses || !parse_written(in, &e, out->s, out->n) ||
            !reserve_written(in, &e, &reserved))
            goto done;
        memset((void *)names, 0, in->marks * sizeof(*names));
        memset(uses, 0, in->marks * sizeof(*uses));
        for (s = in->first; s; s = s->next) {
            if (!s->loader)
                continue;
            i = (size_t)strtoul(s->loader + 1, NULL, 10);
            install = header_name(in, s->output);
            names[i] = install ? added_name(in, s->output, ".INFCONV.Reg") : NULL;
            if (!names[i] || !add_name(in, &added, names[i], 0, install, "AddReg") ||
                !w9_loader(in, s, names[i], &tail))
                goto done;
        }
        if (!unmark(in, &text, out->s, out->n, names, uses))
            goto done;
        append(&text, tail.s ? tail.s : "", tail.n);
        if (text.failed)
            goto done;
        free(out->s);
        *out = text;
        memset(&text, 0, sizeof(text));
        free(tail.s);
        memset(&tail, 0, sizeof(tail));
        for (i = 0; i < in->marks; ++i)
            ((Added *)get(&added, names[i]))->refs = uses[i];
        for (k = in->later; k; k = k->next) {
            const char *before = k->before ? unmark_text(in, k->before, names) : NULL;
            const char *after = unmark_text(in, k->after, names);
            if ((k->before && !before) || !after)
                goto done;
            in->current = k->current;
            change(in, k->rule, k->s, before, after, k->why);
        }
        in->current = NULL;
        free_arena(&e.mem);
        reserved = 0;
    }
    /* W20: the long item lines of the install sections, as written. */
    if (!parse_written(in, &e, out->s, out->n))
        goto done;
    if (!rewrite_written_9x(in, &e, out, &renamed, &reserved))
        goto done;
    free_arena(&e.mem);
    reserved = 0;
    if (!parse_written(in, &e, out->s, out->n))
        goto done;
    for (s = in->first; s; s = s->next) {
        if (!s->used || !s->output || s->kind != OTHER)
            continue;
        header = header_name(in, s->output);
        if (!header)
            goto done;
        install = get(&renamed, header);
        t = section(&e, install ? install : header);
        if (t)
            t->used = 1;
    }
    for (i = 0; i < added.cap; ++i) {
        Added *a = added.items[i].key ? added.items[i].value : NULL;
        if (a && (install = get(&renamed, a->where)) != NULL)
            a->where = install;
    }
    for (t = e.first; t; t = t->next) {
        if (!t->used)
            continue;
        for (l = t->first; l; l = l->next) {
            if (!split(&e, l))
                goto done;
            if (listed(install_lists, COUNT(install_lists), l->key) &&
                strlen(l->raw) > INF_LINE_9X &&
                !long_item(in, &e, t, l, out->s, &edits, &tail, &added, &reserved))
                goto done;
        }
    }
    if ((edits || tail.n) && !apply_edits(out, edits, &tail))
        goto done;
    free_arena(&e.mem);
    /* Read once more: each added name heads one section and is named where
     * the conversion put it (its section and key, on the line as SETUPX
     * reads it) and nowhere else, and a line SETUPX reads across a
     * continuation is within INF_LINE_9X or reported. */
    if (!parse_written(in, &e, out->s, out->n))
        goto done;
    for (t = e.first; t; t = t->next) {
        for (l = t->first; l; l = l->next) {
            if (!split(&e, l))
                goto done;
            if (strlen(l->raw) > INF_LINE_9X && memchr(out->s + l->at, '\n', l->end - l->at)) {
                char number[24];
                sprintf(number, "%lu", l->number);
                note(r, 1, "W20 written line longer than the 9x setup engine reads "
                     "(250 characters) across a continuation, line ", number);
            }
            if (!added.count)
                continue;
            if (*l->key)
                count_name(&e, &added, t, l, l->key, 1);
            for (i = 0; i < l->count; ++i)
                count_name(&e, &added, t, l, l->fields[i], 0);
        }
    }
    if (e.mem.failed || (added.count && !count_headers(&e, out->s, out->n, &added)))
        goto done;
    for (i = 0; i < added.cap; ++i) {
        Added *a = added.items[i].key ? added.items[i].value : NULL;
        if (a && (a->stray || a->seen != a->refs || !section(&e, a->name) ||
                  a->headers != 1)) {
            if (!r->refusal)
                r->refusal = join(&r->mem, "W19 an added section's name is missing, repeated or "
                                  "read elsewhere in the converted INF: ", a->name, "; nothing is written.\r\n");
            goto done;
        }
    }
    for (i = 0; i < renamed.cap; ++i) {
        const char *name = renamed.items[i].key ? renamed.items[i].value : NULL;
        if (name && (!(t = section(&e, name)) || t->headers != 1)) {
            r->refusal = join(&r->mem, "W19 renamed section is missing or repeated: ",
                              name, "; nothing is written.\r\n");
            goto done;
        }
    }
    for (t = e.first; t; t = t->next) {
        if (strlen(t->name) > SECTION_NAME_9X) {
            r->refusal = join(&r->mem, "W19 written section name exceeds 31 characters: ",
                              t->name, "; nothing is written.\r\n");
            goto done;
        }
    }
    ok = 1;
done:
    if (!ok && !r->refusal)
        in->mem.failed = 1;
    free_arena(&e.mem);
    free(text.s);
    free(tail.s);
    return ok;
}

static void identify_sources(Inf *in)
{
    const char *arch = in->run->x64 ? ".amd64" : ".x86";
    in->strings = section(in, "Strings");
    in->names[0] = decorated(in, "SourceDisksNames", arch);
    in->names[1] = section(in, "SourceDisksNames");
    in->sources[0] = decorated(in, "SourceDisksFiles", arch);
    in->sources[1] = section(in, "SourceDisksFiles");
    name_lists(in);
}

static void sha_hex(const unsigned char *data, size_t size, char sha[65])
{
    unsigned char digest[32];
    const char hex[] = "0123456789abcdef";
    unsigned i;
    WkSha256(data, size, digest);
    for (i = 0; i < COUNT(digest); ++i) {
        sha[2 * i] = hex[digest[i] >> 4];
        sha[2 * i + 1] = hex[digest[i] & 15];
    }
    sha[64] = 0;
}

/* Passes over the queue writing sections again after a change of kind; a
 * list section's lines lead to no other section, so two passes suffice for
 * every INF the rules accept, and more means the kinds do not settle. */
#define REWRITE_PASSES 8

/* W23 on 9x: every 8.3 file name the INF gives (copy lists and their
 * sources, CopyFiles=@ files, [SourceDisksFiles] keys and the
 * service images) is taken before any long name is given one; the long
 * names are given theirs as the conversion reaches the lines that ship them,
 * so a file the package never ships (another architecture's list, an
 * omitted framework co-installer) gets none. A source on a disk whose tag
 * is a cabinet keeps its long name: the cabinet's member is not renamed. */
static int prepare83(Inf *in)
{
    Run *r = in->run;
    Section *s, *list;
    Line *l, *row, *disk;
    const char *name, *tagpath;
    size_t i, k;
    int cabinet;
    if (InfConvTargets[r->os].nt)
        return 1;
    for (s = in->first; s; s = s->next) {
        int sources = s == in->sources[0] || s == in->sources[1];
        for (l = s->first; l; l = l->next) {
            const char *names[2] = { NULL, NULL };
            if (!split(in, l))
                return 0;
            if (sources) {
                names[0] = value(in, l->key);
                if (*names[0] && !dos_name(names[0]) && !get(&r->short83, names[0])) {
                    disk = lookup(in, in->names[0], value(in, field(l, 0)));
                    if (!disk)
                        disk = lookup(in, in->names[1], value(in, field(l, 0)));
                    cabinet = disk ? tag_cabinet(in, disk, value(in, field(disk, 3)),
                                                 1, &tagpath) : 0;
                    if (cabinet > 0) {
                        name = slice(&r->mem, names[0], strlen(names[0]));
                        if (!name || !put(&r->mem, &r->short83, name, (void *)name))
                            return 0;
                        note(r, 1, "W23 cabinet member keeps its long name: ", name);
                    }
                }
            } else if (equal(l->key, "ServiceBinary")) {
                names[0] = basename_of(value(in, field(l, 0)));
            } else if (equal(l->key, "CopyFiles")) {
                for (i = 0; i < l->count; ++i) {
                    name = copy_item(in, field(l, i));
                    if (*name == '@') {
                        if (dos_name(name + 1))
                            take83(r, name + 1);
                        continue;
                    }
                    list = *name ? section(in, name) : NULL;
                    for (row = list ? list->first : NULL; row; row = row->next) {
                        if (!split(in, row))
                            return 0;
                        for (k = 0; k < 2; ++k) {
                            name = value(in, field(row, k));
                            if (dos_name(name))
                                take83(r, name);
                        }
                    }
                }
            }
            for (k = 0; k < 2; ++k)
                if (names[k] && dos_name(names[k]))
                    take83(r, names[k]);
        }
    }
    return !in->mem.failed && !r->mem.failed;
}

/* W23: NAME (a value as written, a path or a leaf) ends in a long file name
 * the conversion renamed. */
static const char *renamed83(Run *r, const char *name)
{
    const char *leaf = name, *p, *known;
    for (p = name; *p; ++p)
        if (*p == '\\' || *p == '/')
            leaf = p + 1;
    known = *leaf ? get(&r->short83, leaf) : NULL;
    return known && !equal(known, leaf) ? leaf : NULL;
}

/* W23: whether an AddReg line's data (field 4) is a REG_SZ or
 * REG_EXPAND_SZ value, by the flags field (field 3, none when empty). */
static int string_type(Inf *in, const Line *l)
{
    const char *flags = value(in, field(l, 3));
    unsigned long number = 0;
    char *end;
    if (l->count < 5)
        return 0;
    if (*flags) {
        number = strtoul(flags, &end, 0);
        if (*end)
            return 0;
    }
    /* REG_SZ or REG_EXPAND_SZ, and a row that writes the value (not DELVAL
     * 0x4, KEYONLY 0x10 or KEYONLY_COMMON 0x2000). */
    return ((number & 0x30001UL) == 0 || (number & 0x30001UL) == 0x20000UL) &&
           !(number & 0x2014UL);
}

/* W23: the value is a bare name or a path ending in the name (no command
 * line: a switch or a quote before the last component). */
static int path_value(const char *data, const char *leaf)
{
    const char *p;
    for (p = data; p < leaf; ++p)
        if (*p == '"' || ((*p == ' ' || *p == '\t') && (p[1] == '/' || p[1] == '-')))
            return 0;
    return 1;
}

static int next_physical(const char *text, size_t *at, const char **start, size_t *n);

/* W23: a REG_SZ or REG_EXPAND_SZ AddReg value that is a renamed file's
 * name, or a path ending in it, is given the 8.3 name (the last component
 * only). The written lines are read again, so that the names every copy
 * list gave are known. */
static void registry83(Inf *in, Section *s)
{
    Run *r = in->run;
    Buffer out = {0};
    size_t at = 0, n, k;
    const char *start, *data, *known, *leaf, *text, *p;
    if (!s->rewrite.s || s->rewrite.failed)
        return;
    while (next_physical(s->rewrite.s, &at, &start, &n)) {
        Line tmp = {0};
        const char *eol = start + n;
        const char *copy = NULL;
        char *raw = slice(&in->mem, start, n);
        if (!raw)
            goto fail;
        tmp.raw = raw;
        if (n && split(in, &tmp) && !*tmp.key && string_type(in, &tmp)) {
            data = unquote(&in->mem, tmp.fields[4]);
            if (!data)
                goto fail;
            leaf = renamed83(r, data);
            known = leaf && path_value(data, leaf) ? get(&r->short83, leaf) : NULL;
            if (known) {
                const char **fields = allocate(&in->mem, tmp.count * sizeof(*fields));
                char *head;
                if (!fields)
                    goto fail;
                memcpy(fields, tmp.fields, tmp.count * sizeof(*fields));
                head = slice(&in->mem, data, (size_t)(leaf - data));
                if (!head)
                    goto fail;
                text = join(&in->mem, head, "", known);
                if (text && *tmp.fields[4] == '"') {
                    Buffer q = {0};
                    add(&q, "\"");
                    for (p = text; *p; ++p) {
                        if (*p == '"')
                            add(&q, "\"");
                        append(&q, p, 1);
                    }
                    add(&q, "\"");
                    text = q.failed ? NULL : slice(&in->mem, q.s, q.n);
                    free(q.s);
                }
                if (!text)
                    goto fail;
                fields[4] = text;
                copy = with_fields(in, "", fields, tmp.count);
                if (!copy)
                    goto fail;
                change(in, "W23", s, raw, copy, "8.3 name for a registry value naming a renamed file");
            }
        }
        if (copy)
            add(&out, copy);
        else {
            /* A name the rule leaves (another type, a value that is a
             * command line or reaches a name through a string): reported. */
            if (n && tmp.fields && !*tmp.key)
                for (k = 4; k < tmp.count; ++k) {
                    const char *v = value(in, tmp.fields[k]);
                    if (renamed83(r, v))
                        note(r, 1, "W23 a registry value names a renamed file and is not changed: ", raw);
                }
            append(&out, start, n);
        }
        append(&out, eol, (size_t)((s->rewrite.s + at) - eol));
    }
    if (out.failed || in->mem.failed)
        goto fail;
    free(s->rewrite.s);
    s->rewrite = out;
    return;
fail:
    free(out.s);
    in->mem.failed = 1;
}

/* W23: what the rule does not change, reported once the names are given:
 * an AddReg string value and a DelFiles or RenFiles entry naming a renamed
 * file, on the sections the conversion wrote. */
static void references83(Inf *in)
{
    Run *r = in->run;
    Section *s, *list;
    Line *l, *row;
    size_t i, k;
    if (InfConvTargets[r->os].nt || !r->short83.count)
        return;
    for (s = in->first; s; s = s->next) {
        if (!s->rewritten)
            continue;
        if (s->kind == ADDREG)
            registry83(in, s);
        for (l = s->first; l; l = l->next) {
            if (!split(in, l))
                return;
            if (s->kind == ADDREG) {
                continue;
            }
            if (!equal(l->key, "DelFiles") && !equal(l->key, "RenFiles"))
                continue;
            for (i = 0; i < l->count; ++i) {
                list = section(in, value(in, field(l, i)));
                for (row = list ? list->first : NULL; row; row = row->next) {
                    if (!split(in, row))
                        return;
                    for (k = 0; k < 2 && k < row->count; ++k)
                        if (renamed83(r, value(in, field(row, k)))) {
                            note(r, 1, "W23 a DelFiles or RenFiles entry names a renamed file and is not changed: ",
                                 row->raw);
                            break;
                        }
                }
            }
        }
    }
}

/* W23: L with each of the fields FIRST to LAST (inclusive) that names a
 * file with a long name given that name's 8.3 name, or L as written. */
static const char *fields83(Inf *in, const Line *l, size_t first, size_t last)
{
    const char **fields, *name, *short_name;
    size_t i;
    int changed = 0;
    if (InfConvTargets[in->run->os].nt || !l->count)
        return l->raw;
    fields = allocate(&in->mem, l->count * sizeof(*fields));
    if (!fields)
        return NULL;
    for (i = 0; i < l->count; ++i) {
        fields[i] = l->fields[i];
        if (i < first || i > last)
            continue;
        name = value(in, l->fields[i]);
        short_name = *name == '@' ? short83(in->run, name + 1) : short83(in->run, name);
        if (*name == '@' ? short_name != name + 1 : short_name != name) {
            fields[i] = *name == '@' ? join(&in->mem, "@", "", short_name) : short_name;
            changed = 1;
        }
    }
    return changed ? with_fields(in, l->key, fields, l->count) : l->raw;
}

/* S10: one physical line of TEXT from *AT: its start and end (before the
 * line end, which parse reads the same way), *AT moved past it. */
static int next_physical(const char *text, size_t *at, const char **start, size_t *n)
{
    const char *p = text + *at;
    if (!*p)
        return 0;
    *start = p;
    while (*p && *p != '\r' && *p != '\n')
        ++p;
    *n = (size_t)(p - *start);
    if (*p == '\r')
        ++p;
    if (*p == '\n')
        ++p;
    *at = (size_t)(p - text);
    return 1;
}

/* S10: the part of a line before its comment, blanks trimmed, in OUT. */
static size_t live_part(const char *s, size_t n, char *out, size_t cap)
{
    size_t i, k = 0;
    int quoted = 0;
    for (i = 0; i < n && s[i]; ++i) {
        if (s[i] == '"')
            quoted = !quoted;
        else if (s[i] == ';' && !quoted)
            break;
        if (k + 1 < cap)
            out[k++] = s[i];
    }
    out[k] = 0;
    while (k && whitespace(out[k - 1]))
        out[--k] = 0;
    for (i = 0; whitespace(out[i]); ++i)
        ;
    memmove(out, out + i, k - i + 1);
    return k - i;
}

/* S10: the next field of a model or [Manufacturer] line's value, split at
 * commas, blanks and one pair of quotes taken off. */
static const char *next_value(char **cursor)
{
    char *p = *cursor, *end, *field;
    if (!p)
        return NULL;
    end = strchr(p, ',');
    if (end)
        *end = 0;
    *cursor = end ? end + 1 : NULL;
    field = trim(p);
    if (*field == '"' && strlen(field) > 1 && field[strlen(field) - 1] == '"') {
        field[strlen(field) - 1] = 0;
        ++field;
    }
    return field;
}

/* S10: whether a line outside a comment carries ID as a field. */
static int id_live(const char *text, const char *id)
{
    char buf[1024], *cursor, *eq;
    const char *start, *f;
    size_t at = 0, n;
    while (next_physical(text, &at, &start, &n)) {
        live_part(start, n, buf, sizeof(buf));
        eq = strchr(buf, '=');
        cursor = eq ? eq + 1 : buf;
        while ((f = next_value(&cursor)) != NULL)
            if (equal(f, id))
                return 1;
    }
    return 0;
}

/* S10: a model line the vendor commented out. Before the parse, on the
 * decoded TEXT: a physical line whose first character past blanks is ';',
 * in a section that [Manufacturer] names as a models section (by its own
 * name or with a decoration), whose rest is "name = install, ID[, ID...]"
 * with no further comment mark, continuation or second ';' in front, is
 * enabled (its ';' read as a blank) when a chosen /device ID is one of its
 * IDs and no line outside a comment carries that ID, or when a /model key
 * names that line; with /devices, each such line with an ID no line outside
 * a comment carries is listed, marked as commented out. Nothing else of the
 * INF changes, and the vendor's file is not touched. */
static int enable_commented(Inf *in, char *text)
{
    Run *r = in->run;
    char section_name[256], buf[1024], line_buf[1024], *cursor, *eq;
    const char **models = NULL, *start, *f, *key, *bar, *last, *original;
    size_t at = 0, n, count = 0, cap = 0, i, j, k;
    unsigned long number = 0;
    int in_manufacturer = 0, in_models, enable;
    char num[24];
    if (!r->device_count && !r->list_devices)
        return 1;
    /* The models sections [Manufacturer] names, read as parse would. */
    while (next_physical(text, &at, &start, &n)) {
        k = live_part(start, n, buf, sizeof(buf));
        if (*buf == '[' && k > 1 && buf[k - 1] == ']') {
            buf[k - 1] = 0;
            in_manufacturer = equal(trim(buf + 1), "Manufacturer");
            continue;
        }
        if (!in_manufacturer || !(eq = strchr(buf, '=')))
            continue;
        cursor = eq + 1;
        key = NULL;
        while ((f = next_value(&cursor)) != NULL) {
            const char *name = key ? join(&in->mem, key, ".", f) : slice(&in->mem, f, strlen(f));
            if (!key)
                key = name;
            if (!name || !*f || *f == '%')
                break;
            if (count == cap) {
                const char **grown = allocate(&in->mem, (cap = cap ? cap * 2 : 16) * sizeof(*grown));
                if (!grown)
                    return 0;
                if (count)
                    memcpy((void *)grown, models, count * sizeof(*grown));
                models = grown;
            }
            models[count++] = name;
        }
    }
    if (!count)
        return 1;
    /* Liveness is read on the text as the vendor wrote it, so that a line
     * enabled earlier in this pass does not count as live for a later one. */
    original = slice(&in->mem, text, strlen(text));
    if (!original)
        return 0;
    at = 0;
    *section_name = 0;
    in_models = 0;
    while (next_physical(text, &at, &start, &n)) {
        char *mark;
        ++number;
        k = live_part(start, n, buf, sizeof(buf));
        if (*buf == '[' && k > 1 && buf[k - 1] == ']') {
            const char *name;
            size_t length;
            buf[k - 1] = 0;
            name = trim(buf + 1);
            length = strlen(name);
            if (length >= sizeof(section_name))
                length = sizeof(section_name) - 1;
            memcpy(section_name, name, length);
            section_name[length] = 0;
            for (in_models = 0, i = 0; i < count && !in_models; ++i)
                in_models = equal(models[i], section_name);
            continue;
        }
        if (!in_models || *buf || n >= sizeof(line_buf))
            continue;
        mark = (char *)start;
        while (mark < start + n && whitespace(*mark))
            ++mark;
        if (mark == start + n || *mark != ';' || mark[1] == ';')
            continue;
        k = live_part(mark + 1, n - (size_t)(mark + 1 - start), line_buf, sizeof(line_buf));
        if (!k || line_buf[k - 1] == '\\' || !(eq = strchr(line_buf, '=')) || eq == line_buf)
            continue;
        memcpy(buf, line_buf, k + 1);
        cursor = eq + 1;
        if (!(f = next_value(&cursor)) || !*f || !cursor)
            continue;
        enable = 0;
        sprintf(num, "%lu", number);
        if (r->list_devices) {
            while (!enable && (f = next_value(&cursor)) != NULL)
                enable = *f && !id_live(original, f);
        } else {
            char ids[1024], scan[1024];
            strcpy(ids, cursor);
            for (j = 0; j < r->device_count && !enable; ++j) {
                key = r->devices[j];
                if (r->device_model[j]) {
                    bar = strchr(key, '|');
                    last = strrchr(key, '|');
                    enable = bar && last != bar && (size_t)(bar - key) == strlen(in->inf) &&
                             !strncmp(key, in->inf, (size_t)(bar - key)) &&
                             (size_t)(last - bar - 1) == strlen(section_name) &&
                             same_listed(bar + 1, section_name, (size_t)(last - bar - 1)) &&
                             !strcmp(last + 1, num);
                    continue;
                }
                strcpy(scan, ids);
                cursor = scan;
                while (!enable && (f = next_value(&cursor)) != NULL)
                    enable = equal(f, key);
                if (enable && id_live(original, key))
                    enable = 0;
            }
        }
        if (!enable)
            continue;
        if (in->enabled_count == in->enabled_cap) {
            unsigned long *grown;
            in->enabled_cap = in->enabled_cap ? in->enabled_cap * 2 : 8;
            grown = allocate(&in->mem, in->enabled_cap * sizeof(*grown));
            if (!grown)
                return 0;
            if (in->enabled_count)
                memcpy(grown, in->enabled, in->enabled_count * sizeof(*grown));
            in->enabled = grown;
        }
        in->enabled[in->enabled_count++] = number;
        *mark = ' ';
    }
    return !in->mem.failed;
}

static int convert(Run *r, const char *rel)
{
    Inf in;
    Section *s, *version, *manufacturer;
    const unsigned char *data;
    char *decoded;
    File *previous;
    const char *class_name;
    char count[40];
    Buffer output = {0};
    Line *class_line;
    size_t size, i;
    int ok = 0, passes;
    char sha[65];
    static const char *const header_keys[] = {
        "Signature", "Class", "ClassGuid", "Provider", "DriverVer"
    };
    memset(&in, 0, sizeof(in));
    in.run = r;
    in.inf = rel;
    in.last = &in.first;
    in.tail = &in.queue;
    in.later_last = &in.later;
    if (read_inside(r, &in.mem, rel, &data, &size) != 1) {
        note(r, 1, "Cannot read INF: ", rel);
        goto done;
    }
    sha_hex(data, size, sha);
    sprintf(count, "%lu", (unsigned long)size);
    decoded = decode(&in, data, size);
    r->io->release(r->io->context, data);
    logv(r, "inf", rel, " size ", count, " sha256 ", sha, " encoding ",
         in.encoding == UTF16_BOM ? "UTF-16LE with BOM" :
         in.encoding == UTF16_PLAIN ? "UTF-16LE without BOM" :
         in.encoding == UTF8_BOM ? "UTF-8 with BOM" : "ANSI", (char *)NULL);
    if (decoded)
        in.expansion_limit = strlen(decoded);
    if (!decoded || !enable_commented(&in, decoded) || !parse(&in, decoded)) {
        note(r, 1, "Cannot decode or parse INF: ", rel);
        goto done;
    }
    for (s = in.enabled_count ? in.first : NULL; s; s = s->next) {
        Line *l;
        for (l = s->first; l; l = l->next)
            for (i = 0; i < in.enabled_count; ++i)
                if (l->number == in.enabled[i])
                    l->commented = 1;
    }
    note(r, 0, "INF: ", rel);
    identify_sources(&in);
    version = section(&in, "Version");
    for (i = 0; i < COUNT(header_keys); ++i) {
        Line *h = lookup(&in, version, header_keys[i]);
        logv(r, "inf-version", rel, " ", header_keys[i], " ",
             h ? h->raw : "(none)", (char *)NULL);
    }
    manufacturer = section(&in, "Manufacturer");
    for (class_line = manufacturer ? manufacturer->first : NULL; class_line;
         class_line = class_line->next)
        logv(r, "inf-manufacturer", rel, " ", class_line->raw, (char *)NULL);
    if (r->unicode) {
        if (r->io->language)
            in.local = localized_strings(&in, r->io->language(r->io->context));
    } else {
        in.strings = ascii_strings(&in);
        name_lists(&in);                /* which the lines did not have before */
    }
    class_line = lookup(&in, version, "Class");
    class_name = class_line ? value(&in, field(class_line, 0)) : "";
    if (!prepare83(&in))
        goto done;
    if (!models(&in, manufacturer))
        goto done;
    if (r->list_devices) {
        ok = !in.mem.failed;
        goto done;
    }
    if (!in.models && in.unchosen) {
        note(r, 0, "S9 no chosen device in this INF; not written: ", rel);
        ok = 1;
        goto done;
    }
    if (!in.models) {
        note(r, 1, r->x64 ? "S4 this INF has no models for x64: " :
                            "S4 this INF has no models for x86: ", rel);
        ok = 1;
        goto done;
    }
    if (equal(class_name, "Net"))
        line(&r->report, "Network drivers: rdc-winwdm has no NDIS layer; this conversion "
             "covers the WDM parts only and the adapter is not expected to work.");
    enqueue(&in, manufacturer, MANUFACTURER);
    enqueue(&in, version, VERSION);
    enqueue(&in, section(&in, "ControlFlags"), CONTROL);
    enqueue(&in, section(&in, "DestinationDirs"), DESTINATIONS);
    for (i = 0; i < 2; ++i) {
        enqueue(&in, in.names[i], SOURCES);
        enqueue(&in, in.sources[i], SOURCES);
    }
    for (s = in.first; s; s = s->next) {
        if (!equal(s->name, "Strings") && language_of(s) < 0)
            continue;
        if (r->unicode || s == in.strings)
            enqueue(&in, s, STRINGS);
        else
            note(r, 0, "W17 language section not written: ", s->name);
    }
    /* W9 on 9x: a mark in place of each loader section's name, named on the
     * converted INF (settle_9x). */
    for (s = in.first; s && !r->refusal && !in.mem.failed; s = s->next)
        if (s->w9_image)
            loader_mark(&in, s);
    if (r->refusal || in.mem.failed)
        goto done;
    for (passes = 0; ; ++passes) {
        if (passes == REWRITE_PASSES) {
            note(r, 1, "S8 sections keep changing kind; INF not converted: ", rel);
            goto done;
        }
        in.redo = 0;
        for (s = in.queue; s && !in.mem.failed; s = s->queued) {
            if (s->rewritten && !s->redo)
                continue;
            if (s->redo) {
                free(s->rewrite.s);
                memset(&s->rewrite, 0, sizeof(s->rewrite));
                s->redo = 0;
            }
            rewrite(&in, s);
            s->rewritten = 1;
        }
        if (!in.redo || in.mem.failed)
            break;
    }
    if (r->refusal)
        goto done;
    if (!InfConvTargets[r->os].nt && !in.mem.failed) {
        /* W23: the source lists again, now that the shipped lines have
         * given the long names theirs; then what the rule leaves. */
        for (i = 0; i < 2; ++i) {
            s = in.sources[i];
            if (!s || !s->rewritten || (i && s == in.sources[0]))
                continue;
            free(s->rewrite.s);
            memset(&s->rewrite, 0, sizeof(s->rewrite));
            rewrite(&in, s);
        }
        references83(&in);
    }
    if (r->device_count) {
        sprintf(count, "%lu", (unsigned long)in.unchosen);
        note(r, 0, "S9 model lines left out, no chosen device ID on them: ", count);
        if (in.mem.failed || !prune(&in))
            goto done;
    }
    if (in.mem.failed || !render(&in, &output))
        goto done;
    if (!InfConvTargets[r->os].nt && !settle_9x(&in, &output))
        goto done;
    if (!InfConvTargets[r->os].nt) {
        unsigned long lines = 0, headers = 0;
        size_t k;
        for (k = 0; k < output.n; ++k) {
            if (output.s[k] == '\n')
                ++lines;
            if (output.s[k] == '[' && (k == 0 || output.s[k - 1] == '\n'))
                ++headers;
        }
        if (output.n > INF_BYTES_9X || lines > INF_LINES_9X)
            note(r, 1, "W21 INF exceeds the conservative bounds for the 9x setup engine "
                 "(60 KB or 5,000 lines; larger INFs were refused on 98 SE and Me): ", rel);
        {
            /* W20: any line still longer than the engine reads whole. */
            size_t at = 0, n;
            char number[24];
            unsigned long line_no = 1;
            while (at < output.n) {
                n = 0;
                while (at + n < output.n && output.s[at + n] != '\r' && output.s[at + n] != '\n')
                    ++n;
                if (n > INF_LINE_9X) {
                    sprintf(number, "%lu", line_no);
                    note(r, 1, "W20 written line longer than the 9x setup engine reads "
                         "(250 characters), line ", number);
                }
                at += n;
                if (at < output.n && output.s[at] == '\r')
                    ++at;
                if (at < output.n && output.s[at] == '\n')
                    ++at;
                ++line_no;
            }
        }
        if (r->os == ME && headers > INF_SECTIONS_ME)
            note(r, 1, "W21 more than 700 sections: on Me, INFREAD9 over SETUPX did not "
                 "return on a probe INF with 1,000 extra sections: ", rel);
    }
    previous = get(&r->files, rel);
    if (previous && !previous->from_io) {
        if (!r->whole)
            goto done;
        free((void *)previous->data);
        previous->data = (const unsigned char *)output.s;
        previous->size = output.n;
    } else if (previous) {
        note(r, 1, "P9 converted INF takes precedence over a raw CopyINF: ", rel);
        r->io->release(r->io->context, previous->data);
        previous->data = (const unsigned char *)output.s;
        previous->size = output.n;
        previous->from_io = 0;
    } else if (!add_file(r, rel, (const unsigned char *)output.s, output.n, 0)) {
        goto done;
    }
    output.s = NULL;
    sprintf(count, "%lu", (unsigned long)in.models);
    note(r, 0, "Model lines: ", count);
    if (r->plan) {
        if (equal(class_name, "Net"))
            r->plan_net = 1;
        plan_lines(&in);
    }
    ok = !in.mem.failed;
done:
    free(output.s);
    for (s = in.first; s; s = s->next)
        free(s->rewrite.s);
    free_arena(&in.mem);
    return ok;
}

static int written_checks(Run *r)
{
    File *f;
    Pe p;
    unsigned long size, certificate;
    char sha[65], bytes[24];
    for (f = r->first; f; f = f->next) {
        sha_hex(f->data, f->size, sha);
        sprintf(bytes, "%lu", (unsigned long)f->size);
        logv(r, "file", f->path, " -> ", f->path, " size ", bytes, " sha256 ", sha,
             f->from_io ? " copied" : " converted", (char *)NULL);
        if (!f->from_io)
            continue;
        add(&r->report, "P7 SHA-256 ");
        add(&r->report, sha);
        add(&r->report, "  ");
        ascii(&r->report, f->path);
        add(&r->report, "\r\n");
        if (r->os == W95 && compressed_vxd(f->path) && is_compressed(f) && !f->told)
            note(r, 1, COMPRESSED_VXD, f->path);
        if (!f->image)
            continue;
        if (!pe_open(&p, f->data, f->size)) {
            note(r, 1, "I1 cannot read PE image: ", f->path);
            continue;
        }
        if (p.x64 != r->x64 || p.machine != (r->x64 ? 0x8664 : 0x14c)) {
            note(r, 1, "I1 image machine differs from target: ", f->path);
            continue;
        }
        certificate = directory(&p, 4, &size);
        if (certificate && size && span(&p, certificate, size)) {
            note(r, 0, "Embedded PE signature unchanged; acceptance unchecked: ", f->path);
        } else {
            note(r, 0, "No embedded PE signature: ", f->path);
            if (r->x64 && r->os >= VISTA && f->image == 1)
                note(r, 1, "x64 driver requires an accepted signature, or a test signature and "
                           "bcdedit /set testsigning on: ", f->path);
        }
        if (!pe_imports(r, &p, f))
            note(r, 1, "I1 malformed PE import directory: ", f->path);
    }
    if (r->missing.n) {
        line(&r->report, "Missing functions:");
        append(&r->report, r->missing.s, r->missing.n);
        note(r, 0, "I8 ", "Run INFCONV on the target NT system for its own export check.");
    }
    return !r->mem.failed && !r->missing.failed && !r->report.failed && !r->console.failed;
}

typedef struct PathItem PathItem;
struct PathItem {
    PathItem *next;
    const char *rel;
    int folder;
};

typedef struct {
    Run *r;
    PathItem *first;
    PathItem **last;
} Listing;

static int visit(void *arg, const char *name, int folder)
{
    Listing *l = arg;
    PathItem *item;
    if (equal(name, ".") || equal(name, ".."))
        return 1;
    if (basename_of(name) != name || !*name || !safe_relative(name))
        return 0;
    item = allocate(&l->r->mem, sizeof(*item));
    if (!item)
        return 0;
    item->rel = slice(&l->r->mem, name, strlen(name));
    if (!item->rel)
        return 0;
    item->folder = folder;
    item->next = NULL;
    *l->last = item;
    l->last = &item->next;
    return 1;
}

/* Stable merge sort avoids relying on a C library sort in the kit. */
static PathItem *sort_items(PathItem *first)
{
    PathItem *middle, *fast, *right, *left, *result, **tail = &result;
    if (!first || !first->next)
        return first;
    middle = first;
    fast = first->next;
    while (fast && fast->next) {
        middle = middle->next;
        fast = fast->next->next;
    }
    right = sort_items(middle->next);
    middle->next = NULL;
    left = sort_items(first);
    while (left && right) {
        if (compare(left->rel, right->rel) <= 0) {
            *tail = left;
            left = left->next;
        } else {
            *tail = right;
            right = right->next;
        }
        tail = &(*tail)->next;
    }
    *tail = left ? left : right;
    return result;
}

static int list_folder(Run *r, const char *path, PathItem **first)
{
    Listing list;
    list.r = r;
    list.first = NULL;
    list.last = &list.first;
    if (!r->io->list(r->io->context, path, visit, &list))
        return 0;
    *first = sort_items(list.first);
    return 1;
}

static int skipped(Run *r, const char *prefix, PathItem *item)
{
    const char *rel, *path, *key;
    char *real;
    PathItem *children;
    for (; item; item = item->next) {
        rel = *prefix ? join(&r->mem, prefix, "/", item->rel) : item->rel;
        if (!rel)
            return 0;
        if (!item->folder) {
            if (!get(&r->files, rel) && !get(&r->renamed, rel)) {
                report_only(r, "P6 skipped: ", rel);
                logv(r, "file", rel, " skipped", (char *)NULL);
            }
            continue;
        }
        path = join(&r->mem, r->input, "/", rel);
        if (!path)
            return 0;
        real = r->io->absolute(r->io->context, path);
        if (!real || !within(r->input, real) || get(&r->skipped, real)) {
            free(real);
            note(r, 0, "P6 skipped folder alias: ", rel);
            continue;
        }
        key = slice(&r->mem, real, strlen(real));
        if (!key || !put(&r->mem, &r->skipped, key, r)) {
            free(real);
            return 0;
        }
        if (!list_folder(r, real, &children)) {
            free(real);
            note(r, 1, "P6 could not inspect folder: ", rel);
            continue;
        }
        free(real);
        if (!skipped(r, rel, children))
            return 0;
    }
    return 1;
}

static int target_index(const char *arg)
{
    size_t i;
    for (i = 0; i < InfConvTargetCount; ++i)
        if (equal(arg, InfConvTargets[i].id))
            return (int)i;
    return -1;
}

static int fail(Run *r, const char *text)
{
    size_t n = strlen(text);
    char *bare;
    if (r->io->output)
        r->io->output(r->io->context, text);
    while (n && (text[n - 1] == '\r' || text[n - 1] == '\n'))
        --n;
    bare = slice(&r->mem, text, n);
    logv(r, "error", bare ? bare : "", (char *)NULL);
    return 2;
}

static int usage(Run *r)
{
    size_t i;
    if (!r->io->output)
        return 0;
    r->io->output(r->io->context, TOOL " ");
    r->io->output(r->io->context, InfConvVersion);
    r->io->output(r->io->context, "\r\nINFCONVC <driver folder> [/os ID] [/arch x86|x64] "
                  "[/out DIR] [/inf NAME] [/report FILE] [/unicode] [/quiet]\r\n"
                  "         [/device:ID]... | /devices\r\n");
    for (i = 0; i < InfConvTargetCount; ++i) {
        r->io->output(r->io->context, InfConvTargets[i].id);
        r->io->output(r->io->context, "  ");
        r->io->output(r->io->context, InfConvTargets[i].name);
        r->io->output(r->io->context, "\r\n");
    }
    r->io->output(r->io->context, "/unicode keeps Unicode text (UTF-16LE), "
                  "for w2k and later.\r\n");
    r->io->output(r->io->context, "/device:ID keeps only the devices with this hardware "
                  "or compatible ID (repeat it for more); /model:INF|section|line only that "
                  "model line;\r\n/devices lists the devices with those keys.\r\n");
    return 0;
}

static char *absolute(Run *r, const char *path)
{
    char *resolved = r->io->absolute(r->io->context, path);
    char *result = NULL;
    size_t n;
    if (resolved) {
        n = strlen(resolved);
        while (n > 1 && separator(resolved[n - 1]) &&
               !(n == 3 && resolved[1] == ':'))
            --n;
        result = slice(&r->mem, resolved, n);
        free(resolved);
    }
    return result;
}

int InfConvOutName(char *dest, size_t cap, const char *folder, const char *os,
                   int x64, unsigned long i)
{
    const char *base = basename_of(folder);
    char suffix[24];
    size_t parent = (size_t)(base - folder);
    int w95 = !strcmp(os, "w95");
    if (!*base || (w95 && i > 99) ||
        (w95 ? parent : strlen(folder) + strlen(os)) + 16 > cap)
        return 0;
    if (i < 2)
        suffix[0] = 0;
    else
        sprintf(suffix, "-%lu", i);
    /* Windows 95 copies only from a folder it can name in 8.3 form. */
    if (w95)
        sprintf(dest, "%.*sINF95%s", (int)parent, folder, suffix);
    else
        sprintf(dest, "%s-%s-%s%s", folder, os, x64 ? "x64" : "x86", suffix);
    return 1;
}

/* Every folder of PATH is an 8.3 name; the other characters DOS allows in
 * one ('~' of a short alias among them) count as its letters. */
static int short_path(const char *path)
{
    char part[13];
    size_t n = 0;
    for (;; ++path) {
        if (*path && *path != '\\' && *path != '/') {
            if (n < sizeof(part) - 1)
                part[n] = strchr("~$%'@!#()^&{}`", *path) ? '_' : *path;
            ++n;
            continue;
        }
        if (n && !(n == 2 && part[1] == ':')) {
            if (n >= sizeof(part))
                return 0;
            part[n] = 0;
            if (!dos_name(part))
                return 0;
        }
        n = 0;
        if (!*path)
            return 1;
    }
}

static const char *default_out(Run *r)
{
    char *path;
    size_t cap = strlen(r->input) + 64;
    int exists;
    unsigned long i;
    path = allocate(&r->mem, cap);
    if (!path)
        return NULL;
    for (i = 1; i != 0; ++i) {
        if (!InfConvOutName(path, cap, r->input, InfConvTargets[r->os].id, r->x64, i))
            return NULL;
        exists = r->io->exists(r->io->context, path);
        if (!exists)
            return absolute(r, path);
        if (exists < 0)
            return NULL;
    }
    return NULL;
}

static int create(Run *r, const char *path, const void *data, size_t n, int folder)
{
    Created *c = allocate(&r->mem, sizeof(*c));
    if (!c)
        return 0;
    c->path = slice(&r->mem, path, strlen(path));
    if (!c->path ||
        !(folder ? r->io->mkdir(r->io->context, path) :
                   r->io->write(r->io->context, path, data, n)))
        return 0;
    c->folder = folder;
    c->next = r->created;
    r->created = c;
    return 1;
}

/* P8: hold a folder the run writes into (pin), then require that it
 * resolves to exactly its own path, outside the driver folder. Checking
 * once before creation is not enough: a folder swapped for a link between
 * the check and the writes would carry the package, or its removal, into
 * another folder. Once held, neither it nor a folder above it can be
 * renamed or replaced until unpin, so writes by name stay inside it. */
static int hold(Run *r, const char *dir)
{
    char *real;
    const char *key;
    int ok;
    if (get(&r->held, dir))
        return 1;
    if (r->io->pin) {
        r->pinned = 1;
        if (r->io->pin(r->io->context, dir) != 1)
            return 0;
    }
    real = r->io->absolute(r->io->context, dir);
    ok = real && within(dir, real) && within(real, dir) && !within(r->input, real);
    free(real);
    key = ok ? slice(&r->mem, dir, strlen(dir)) : NULL;
    return key && put(&r->mem, &r->held, key, r);
}

/* A folder inside the output folder: made by this run and held. The
 * output folder was empty, so one that exists and is not held appeared
 * during the run and is not used. */
static int out_folder(Run *r, const char *dir)
{
    int exists;
    if (get(&r->held, dir))
        return 1;
    exists = r->io->exists(r->io->context, dir);
    if (!exists && !create(r, dir, NULL, 0, 1))
        return 0;
    if (!exists && hold(r, dir))
        return 1;
    if (!r->refusal)
        r->refusal = join(&r->mem, "P8 output subfolder ",
                          dir + strlen(r->out) + 1, " is not a plain folder made by "
                          "this run; nothing is kept.\r\n");
    return 0;
}

static int ensure_dir(Run *r, const char *dir)
{
    const char *end;
    char *parent;
    int exists = r->io->exists(r->io->context, dir);
    if (exists)
        return exists == 1;
    end = basename_of(dir);
    if (end == dir || !*end)
        return 0;
    if (end > dir + 1 && end[-2] != ':')
        --end;
    parent = slice(&r->mem, dir, (size_t)(end - dir));
    return parent && !within(r->input, dir) && ensure_dir(r, parent) &&
           create(r, dir, NULL, 0, 1);
}

static int write_file(Run *r, const char *rel, const void *data, size_t n)
{
    char *dest, *p;
    const char *resolved;
    /* Every path written was checked when it was listed or built; checked
     * again here, before any folder is made, so none is made outside. */
    if (!safe_relative(rel))
        return 0;
    dest = join(&r->mem, r->out, "/", rel);
    if (!dest)
        return 0;
    p = dest + strlen(r->out) + 1;
    while ((p = strchr(p, '/')) != NULL) {
        *p = 0;
        if (!out_folder(r, dest))
            return 0;
        *p++ = '/';
    }
    /* The folders are held; the file's own path is checked last. */
    resolved = absolute(r, dest);
    if (!resolved || !within(r->out, resolved) || within(r->input, resolved))
        return 0;
    return create(r, dest, data, n, 0);
}

/* The command line with the folders and the report file as placeholders,
 * so the log names no other path of the machine (section 9.1). */
static void log_command(Run *r, int argc, const char *const *argv)
{
    Buffer b = {0};
    int i;
    add(&b, basename_of(argv[0] ? argv[0] : "INFCONVC"));
    add(&b, " <input folder>");
    for (i = 2; i < argc; ++i) {
        add(&b, " ");
        if (i > 2 && (equal(argv[i - 1], "/out") || equal(argv[i - 1], "/report")))
            add(&b, equal(argv[i - 1], "/out") ? "<output folder>" : "<report file>");
        else
            add(&b, argv[i]);
    }
    logv(r, "command", b.failed ? "" : b.s, (char *)NULL);
    free(b.s);
}

static void log_system(Run *r, const char *running, int x64)
{
    InfConvSystem s;
    char text[160];
    memset(&s, 0, sizeof(s));
    if (r->io->sysinfo && r->io->sysinfo(r->io->context, &s)) {
        sprintf(text, "%lu.%lu build %lu, %s, %s, language %04X, ANSI code page %u",
                s.major, s.minor, s.build, s.platform == 1 ? "9x" :
                s.platform == 2 ? "NT" : "other platform", s.x64 ? "64-bit" : "32-bit",
                s.language, s.codepage);
        logv(r, "system", text, s.extra ? ", " : "", s.extra ? s.extra : "", (char *)NULL);
    }
    sprintf(text, "%lu", r->build);
    logv(r, "system-id", running ? running : "(not given)", " build ", text,
         x64 ? " x64" : " x86", (char *)NULL);
}

/* A path resolved again just before it is written is still outside the
 * driver folder (a folder on the way may have been replaced by a link). */
static int outside_input(Run *r, const char *path)
{
    const char *resolved = absolute(r, path);
    return resolved && !within(r->input, resolved);
}

/* A file written outside the output folder (the /report copy, the failure
 * log beside it): its folder is held, which checks that it resolves to
 * itself outside the driver folder and keeps it from being renamed or
 * replaced until unpin, after the write and any removal; the file's own
 * path is then resolved again. */
static int hold_parent(Run *r, const char *path)
{
    const char *end = basename_of(path);
    char *parent;
    if (end == path)
        return 0;
    /* A root keeps its separator ("/", "C:/"), as ensure_dir does. */
    if (end > path + 1 && end[-2] != ':')
        --end;
    parent = slice(&r->mem, path, (size_t)(end - path));
    return parent && hold(r, parent) && outside_input(r, path);
}

/* INFCONV.PLN: what is needed to install the package, for programs. Its first
 * line tells a reader whether it is for this system and this form. */
static int write_plan(Run *r, const char *result)
{
    Buffer b = {0};
    Renamed *n;
    const File *f;
    const char *p = r->missing.s, *end;
    int ok;
    for (n = r->renames; n; n = n->next) {
        f = get(&r->files, n->source);
        /* A later INF may have brought a file of that name, which HOSTCTL
         * would take for the driver. */
        if (!f || get(&r->files, n->file) || get(&r->files, n->given) || !write_file(r, n->given, f->data, f->size))
            return 0;
    }
    add(&b, "plan=1\r\ntarget=");
    add(&b, InfConvTargets[r->os].id);
    add(&b, r->x64 ? "-x64\r\nresult=" : "-x86\r\nresult=");
    add(&b, result);
    add(&b, "\r\n");
    if (r->plan_kmdf)
        add(&b, "needs=kmdf\r\n");
    if (r->plan_net)
        add(&b, "needs=net\r\n");
    append(&b, r->planned.s, r->planned.n);
    while (r->missing.n && *p) {
        for (end = p; *end && *end != '\r' && *end != '\n'; ++end)
            ;
        add(&b, "missing=");
        append(&b, p, (size_t)(end - p));
        add(&b, "\r\n");
        for (p = end; *p == '\r' || *p == '\n'; ++p)
            ;
    }
    ok = !b.failed && write_file(r, "INFCONV.PLN", b.s, b.n);
    free(b.s);
    return ok;
}

static int execute(Run *r, int argc, const char *const *argv)
{
    const char *options[5] = {0};
    const char *const switches[] = {"/os", "/arch", "/out", "/inf", "/report"};
    const char *running, *message, *report_path, *extra;
    char number[16];
    const InfConvIO *io = r->io;
    const char *const signing[] = {
        "This target has no driver signing requirement for the package.",
        "This target warns about the unsigned package and installs if accepted.",
        "This x64 target loads kernel drivers only with an accepted signature."
    };
    PathItem *items, *item, *out_items;
    File *f;
    int i, running_os, host_x64 = 0, exists, written = 0, rc;
    size_t j;
    if (argc == 2 && equal(argv[1], "/?"))
        return usage(r);
    logv(r, "tool", TOOL " ", InfConvVersion, " build ", InfConvBuild, (char *)NULL);
    if (argc < 2 || !*argv[1])
        return fail(r, "Driver folder required. Use /? for syntax.\r\n");
    r->devices = allocate(&r->mem, (size_t)argc * sizeof(*r->devices));
    r->device_hit = allocate(&r->mem, (size_t)argc);
    r->device_model = allocate(&r->mem, (size_t)argc);
    if (!r->devices || !r->device_hit || !r->device_model)
        return fail(r, "Not enough memory.\r\n");
    memset(r->device_hit, 0, (size_t)argc);
    memset(r->device_model, 0, (size_t)argc);
    for (i = 2; i < argc; ++i) {
        if (equal(argv[i], "/devices") && !r->list_devices) {
            r->list_devices = 1;
            continue;
        }
        if (equal(argv[i], "/device") || starts(argv[i], "/device:") ||
            starts(argv[i], "/model:")) {
            /* An ID is never empty and never a switch; a /model key is
             * INF|models section|line, as /devices prints them. */
            int model = starts(argv[i], "/model:") != NULL;
            const char *id = equal(argv[i], "/device") ? (++i < argc ? argv[i] : "") :
                             argv[i] + (model ? 7 : 8);
            if (!*id || *id == '/' ||
                (model && (!strchr(id, '|') || strchr(id, '|') == strrchr(id, '|'))))
                return fail(r, "Invalid command line. Use /? for syntax.\r\n");
            r->device_model[r->device_count] = (char)model;
            r->devices[r->device_count++] = id;
            continue;
        }
        if (equal(argv[i], "/plan") && !r->plan) {
            r->plan = 1;
            continue;
        }
        if (equal(argv[i], "/quiet") && !r->quiet) {
            r->quiet = 1;
            continue;
        }
        if (equal(argv[i], "/unicode") && !r->unicode) {
            r->unicode = 1;
            continue;
        }
        for (j = 0; j < COUNT(switches); ++j)
            if (equal(argv[i], switches[j]))
                break;
        if (j == COUNT(switches) || options[j] || ++i == argc || !*argv[i])
            return fail(r, "Invalid command line. Use /? for syntax.\r\n");
        options[j] = argv[i];
    }
    if (r->list_devices && r->device_count)
        return fail(r, "/devices lists every device; it takes no /device or /model. "
                    "Use /? for syntax.\r\n");
    log_command(r, argc, argv);
    running = io->system ? io->system(io->context, &host_x64, &r->build) : NULL;
    log_system(r, running, host_x64);
    running_os = target_index(running);
    if (io->system && running_os < 0)
        return fail(r, "The running system is unsupported.\r\n");
    r->os = options[0] ? target_index(options[0]) : running_os;
    r->x64 = options[1] ? equal(options[1], "x64") : host_x64;
    if (r->os < 0 || (options[1] && !r->x64 && !equal(options[1], "x86")) ||
        (r->x64 && !InfConvTargets[r->os].x64))
        return fail(r, "Unsupported target system or architecture.\r\n");
    logv(r, "target", InfConvTargets[r->os].id, " ", r->x64 ? "x64" : "x86",
         options[0] ? ", system chosen" : ", system detected",
         options[1] ? ", architecture chosen" : ", architecture detected", (char *)NULL);
    if (r->unicode && r->os < W2K)
        return fail(r, "/unicode is for Windows 2000 and later: the setup engines of "
                    "Windows 95, 98 and Me and HOSTCTL on NT 3.x and 4.0 read INFs "
                    "as bytes.\r\n");
    if (!io->absolute || !io->read || !io->release || !io->list ||
        !io->exists || !io->mkdir || !io->write || !io->remove)
        return fail(r, "File callbacks required.\r\n");
    r->running = r->os == running_os && host_x64 == r->x64;
    r->profile = r->x64 || r->os > XP ? -1 : r->os;
    if (r->os == W95 && r->running && r->build >= 1111)
        r->profile = 5;
    else if (r->profile > W95)
        ++r->profile;
    r->input = absolute(r, argv[1]);
    if (r->input)
        logv(r, "input", r->input, (char *)NULL);
    if (!r->input || !list_folder(r, r->input, &items))
        return fail(r, "Cannot list the driver folder.\r\n");
    if (options[3] && (!ends(options[3], ".inf") ||
        basename_of(options[3]) != options[3] || !safe_relative(options[3])))
        return fail(r, "/inf requires the name of a top-level INF.\r\n");
    if (r->list_devices) {
        /* S9: the devices each INF offers the target; nothing is written. */
        for (item = items; item; item = item->next) {
            if (item->folder || !ends(item->rel, ".inf") ||
                (options[3] && !equal(item->rel, options[3])))
                continue;
            if (!convert(r, item->rel))
                return fail(r, r->refusal ? r->refusal : "The INF could not be read.\r\n");
        }
        return 0;
    }
    r->out = options[2] ? absolute(r, options[2]) : default_out(r);
    if (r->out)
        logv(r, "output", r->out, (char *)NULL);
    if (!r->out || within(r->input, r->out))
        return fail(r, "Output must be outside the driver folder.\r\n");
    exists = io->exists(io->context, r->out);
    if (exists < 0 || (exists && (!list_folder(r, r->out, &out_items) || out_items)))
        return fail(r, "Output folder is not empty or cannot be opened.\r\n");
    if (options[4]) {
        /* Taken only once it passes: the failure log goes beside it. */
        extra = absolute(r, options[4]);
        if (!extra || within(r->input, extra) ||
            io->exists(io->context, extra) != 0)
            return fail(r, "Report copy requires a new path outside the driver folder.\r\n");
        r->extra = extra;
    }
    line(&r->report, TOOL " conversion report");
    if (r->unicode)
        line(&r->report, "W17 Unicode text kept: INFs written UTF-16LE with a byte order mark.");
    note(r, 0, "Target: ", InfConvTargets[r->os].id);
    note(r, 0, "Architecture: ", r->x64 ? "x64" : "x86");
    if (r->os == W2K)
        line(&r->report, "I2 Windows 2000 catalog profile: SP4.");
    if (r->os == W95)
        note(r, 0, "I2 Windows 95 catalog profile: ", r->profile == 5 ? "OSR2" : "retail");
    if (r->os == W95 && !short_path(r->out)) {
        static const char note83[] = "W23 Windows 95 may not copy from a folder whose path "
            "has a long name. Before installing from this folder, copy it to a short "
            "path, for example C:\\DRIVER.";
        line(&r->report, note83);
        line(&r->console, note83);
    }
    line(&r->report, signing[r->os < W2K ? 0 : (r->x64 && r->os >= VISTA) ? 2 : 1]);
    line(&r->report, "I7 Names looked up at run time are not checked.");
    for (item = items; item; item = item->next) {
        if (item->folder || !ends(item->rel, ".inf") ||
            (options[3] && !equal(item->rel, options[3])))
            continue;
        if (!convert(r, item->rel))
            return fail(r, r->refusal ? r->refusal :
                        "Conversion failed before writing the output package.\r\n");
    }
    /* S9: an INF of the folder that a written INF includes is converted
     * whole, whether the choice left it out or cut it (the sections a Needs
     * names may be reached only by devices not chosen), its whole output
     * taking the place of the cut one; when it still is not written, nothing
     * is. Each is converted whole once, so an include cycle ends; an INF it
     * includes in turn is taken on the next pass. */
    if (r->device_count) {
        Map tried = {0};
        size_t saved = r->device_count;
        int again = 1;
        while (again) {
            again = 0;
            for (item = items; item; item = item->next) {
                if (item->folder || !ends(item->rel, ".inf") ||
                    !get(&r->included, item->rel) || get(&tried, item->rel))
                    continue;
                if (!put(&r->mem, &tried, item->rel, r))
                    return fail(r, "Not enough memory.\r\n");
                again = 1;
                note(r, 0, "S9 converted whole, as a written INF includes it: ", item->rel);
                r->device_count = 0;
                r->whole = 1;
                exists = convert(r, item->rel);
                r->whole = 0;
                r->device_count = saved;
                f = get(&r->files, item->rel);
                if (!exists || !f || f->from_io) {
                    message = join(&r->mem, "S9 the included INF ", item->rel,
                                   " could not be written; nothing is written.\r\n");
                    return fail(r, r->refusal ? r->refusal : message ? message :
                                "S9 an included INF could not be written.\r\n");
                }
            }
        }
    }
    for (j = 0; j < r->device_count; ++j)
        if (!r->device_hit[j]) {
            message = join(&r->mem, "S9 no model line for the target carries the chosen ID ",
                           r->devices[j], "; nothing is written.\r\n");
            return fail(r, message ? message : "S9 a chosen ID is on no model line.\r\n");
        }
    for (f = r->first; f; f = f->next)
        if (!f->from_io)
            ++written;
    if (!written) {
        if (r->console.n && io->output)
            io->output(io->context, r->console.s);
        return fail(r, "No INF has models for the requested target.\r\n");
    }
    if (!put(&r->mem, &r->skipped, r->input, r) || !skipped(r, "", items) ||
        !written_checks(r))
        return fail(r, r->refusal ? r->refusal : "Could not finish preparing the package.\r\n");
    report_path = join(&r->mem, r->out, "/", "INFCONV.TXT");
    if (!report_path || get(&r->files, "INFCONV.TXT") || get(&r->files, "INFCONV.LOG") ||
        (r->plan && get(&r->files, "INFCONV.PLN")))
        return fail(r, "Package contains the reserved name INFCONV.TXT or INFCONV.LOG.\r\n");
    if (r->extra && within(r->out, r->extra) &&
        !(within(report_path, r->extra) && within(r->extra, report_path)))
        return fail(r, "Report copy must be outside the output package.\r\n");
    if (!ensure_dir(r, r->out))
        return fail(r, "Could not create the output folder.\r\n");
    if (!hold(r, r->out))
        return fail(r, "P8 the output folder is not a plain folder outside the "
                    "driver folder; nothing is kept.\r\n");
    r->out_ready = 1;
    for (f = r->first; f; f = f->next) {
        if (!write_file(r, f->path, f->data, f->size)) {
            if (r->refusal)
                return fail(r, r->refusal);
            message = join(&r->mem, "Could not write output file: ", f->path, "\r\n");
            return fail(r, message ? message : "Could not write output file.\r\n");
        }
    }
    if (!write_file(r, "INFCONV.TXT", r->report.s, r->report.n) ||
        (r->extra && !within(r->out, r->extra) &&
         (!hold_parent(r, r->extra) ||
          !create(r, r->extra, r->report.s, r->report.n, 0))))
        return fail(r, "Could not write the report.\r\n");
    rc = r->missing.n ? 1 : r->warning ? 3 : 0;
    sprintf(number, "%d", rc);
    if (r->plan && !write_plan(r, number))
        return fail(r, r->refusal ? r->refusal : "Could not write the plan.\r\n");
    logv(r, "exit", number, (char *)NULL);
    if (r->log.failed || !write_file(r, "INFCONV.LOG", r->log.s, r->log.n)) {
        r->logged = 1;
        return fail(r, "Could not write the debug log.\r\n");
    }
    r->logged = 1;
    if (io->written)
        io->written(io->context, r->out);
    if (io->output) {
        if (!r->quiet) {
            for (f = r->first; f; f = f->next) {
                if (!f->from_io) {
                    io->output(io->context, "Written: ");
                    io->output(io->context, f->path);
                    io->output(io->context, "\r\n");
                }
            }
            if (r->console.n)
                io->output(io->context, r->console.s);
            io->output(io->context, "Missing functions:\r\n");
        }
        if (r->missing.n)
            io->output(io->context, r->missing.s);
    }
    return rc;
}

/* Section 9.1: a failing run's log, as far as it got, in the output folder
 * when it exists, else beside the /report file, else nowhere. */
static void failure_log(Run *r)
{
    const char *folder = NULL, *path;
    if (r->logged)
        return;
    logv(r, "exit", "2", (char *)NULL);
    if (r->out_ready)
        folder = r->out;
    else if (r->extra && basename_of(r->extra) != r->extra)
        folder = slice(&r->mem, r->extra, (size_t)(basename_of(r->extra) - r->extra - 1));
    path = !folder ? NULL : *folder ? join(&r->mem, folder, "/", "INFCONV.LOG") :
           "/INFCONV.LOG";
    if (!r->io->output)
        ;
    else if (!folder)
        r->io->output(r->io->context, "No debug log was written because the conversion stopped "
                      "before its output folder was made; the reason is shown above. "
                      "Run INFCONVC with /report FILE to keep one.\r\n");
    else if (!path || r->log.failed ||
             (!r->out_ready && (!r->input || !hold_parent(r, path))) ||
             !r->io->write(r->io->context, path, r->log.s, r->log.n))
        r->io->output(r->io->context, "Could not write the debug log INFCONV.LOG.\r\n");
    else
        r->io->output(r->io->context, r->out_ready ?
                      "Debug log: INFCONV.LOG in the output folder.\r\n" :
                      "Debug log: INFCONV.LOG beside the /report file.\r\n");
}

int InfConvRun(int argc, const char *const *argv, const InfConvIO *io, char **missing)
{
    Run r;
    File *f;
    Created *c;
    int result;
    if (missing)
        *missing = NULL;
    if (!io)
        return 2;
    memset(&r, 0, sizeof(r));
    r.io = io;
    r.last = &r.first;
    r.imports.sensitive = 1;
    result = execute(&r, argc, argv);
    /* P8: files go while their folders are still held, so a removal by
     * name cannot reach another folder; the log is written into the held
     * output folder; folders go after unpin, since a held folder cannot be
     * removed. */
    if (result == 2) {
        for (c = r.created; c; c = c->next)
            if (!c->folder && !io->remove(io->context, c->path, 0))
                fail(&r, "Could not remove a partial output object.\r\n");
        failure_log(&r);
    }
    if (r.pinned && io->unpin)
        io->unpin(io->context);
    if (result == 2) {
        for (c = r.created; c; c = c->next)
            if (c->folder && !(r.out_ready && within(c->path, r.out)) &&
                !io->remove(io->context, c->path, 1) && io->output)
                io->output(io->context, "Could not remove a partial output folder.\r\n");
    }
    for (f = r.first; f; f = f->next) {
        if (f->from_io)
            io->release(io->context, f->data);
        else
            free((void *)f->data);
    }
    if (missing && result != 2)
        *missing = r.missing.s;
    else
        free(r.missing.s);
    free(r.report.s);
    free(r.console.s);
    free(r.log.s);
    free(r.planned.s);
    free_arena(&r.mem);
    return result;
}

int InfConvKeepOut(const char *now, const char *last_default)
{
    return now && *now && (!last_default || strcmp(now, last_default) != 0);
}

void InfConvFree(char *text)
{
    free(text);
}
