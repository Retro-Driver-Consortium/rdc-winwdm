/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "infconv_core.h"
#include "drvnames.h"
#include "../hostctl_ndis6_names.h"
#include "../../include/rdckver.h"
#include "../../include/wkn6imports.h"
#include "../../rt/wkrt.h"
#include "../../rt/rtsha256.h"
#include <limits.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#ifndef INFCONV_BUILD
#define INFCONV_BUILD "unversioned"
#endif

#ifdef WK_KIT_VERSION
const char InfConvVersion[] = WK_KIT_STRINGIFY(WK_KIT_VERSION);
#else
const char InfConvVersion[] = "1.3";
#endif
const char InfConvBuild[] = INFCONV_BUILD;
#define TOOL "RDC INF Converter"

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
    int from_io, image, route_b;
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
    int os, x64, profile, running, quiet, warning, adopt, unicode, out_ready, source;
    int logged, pinned, wkn6, ndis6_import;
    const unsigned char *wkn6_loader;
    size_t wkn6_loader_size;
    char wkn6_loader_sha[65];
    unsigned long build;
    /* S9: the hardware or compatible IDs chosen with /device (none chosen:
     * every device), and which of them a kept model line carried;
     * list_devices: /devices lists the devices and writes nothing. */
    const char **devices;
    char *device_hit, *device_model;
    size_t device_count;
    int list_devices;
    /* W16: the import address slot of ndis.sys!NdisMRegisterMiniport in
     * the image being read, 0 when it has none. */
    unsigned long register_slot;
    int adopt_possible;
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
} Run;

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
       DESTINATIONS, STRINGS, SOURCES, DELREG };
typedef struct SectionBoundary SectionBoundary;
struct SectionBoundary {
    SectionBoundary *previous;
    /* The insertion link also marks an empty definition. */
    Line **start;
};
typedef struct Section Section;
struct Section {
    Section *next, *queued;
    const char *name, *output;
    size_t header_at, header_end;
    int headers, keep_empty, omitted_copy;
    Section *install_parent;
    const char *install_suffix;
    Line *first, **last;
    SectionBoundary *boundary;
    Map keys;
    Buffer rewrite;
    /* W9 on 9x: the mark written in place of the loader section's name
     * until settle_9x names it on the converted INF. */
    const char *loader;
    /* W9: the first hardware ID of the first model line naming this install section. */
    const char *device_id;
    int used, kind, ethernet, fallback_probe, model_declared, has_models, repeated;
    /* W9 on 9x: the service and image of the loader section (w9_loader). */
    const char *w9_service, *w9_image;
    int w9_ambiguous;
    /* S5: reached as a models section, as an install section. */
    int models_role, install_role, wkn6_directives;
    /* S9: /devices has listed this models section (two [Manufacturer]
     * entries can name one). */
    int listed;

    /* Set once rewrite has written the section's lines; redo once they are
     * to be written again under a new kind. */
    int rewritten, redo;
};

typedef struct {
    Run *run;
    Arena mem;
    Map sections, ids, requested, model_outputs;
    Section *first, **last, *queue, **tail;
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
    int encoding, net, probe, generic, ndis6, wkn6_probe;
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
    if (s) {
        s->repeated = 1;
        return s;
    }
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
                if (in->run->wkn6 && s->repeated) {
                    SectionBoundary *boundary = allocate(&in->mem, sizeof(*boundary));
                    if (!boundary)
                        return 0;
                    boundary->previous = s->boundary;
                    boundary->start = s->last;
                    s->boundary = boundary;
                }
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
                       unsigned depth, size_t *budget)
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
            if (!value || !expand_into(in, b, value, active, depth + 1, budget))
                return 0;
        } else {
            if ((size_t)(end - p + 1) > in->expansion_limit - b->n)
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

static const char *expand(Inf *in, const char *text)
{
    Buffer b = {0};
    Line *active[16];
    size_t budget = in->expansion_limit;
    const char *result = text;
    if (!text || !strchr(text, '%'))
        return text;
    if (expand_into(in, &b, text, active, 0, &budget))
        result = slice(&in->mem, b.s, b.n);
    if (b.failed)
        in->mem.failed = 1;
    free(b.s);
    return result;
}

static const char *value(Inf *in, const char *text)
{
    const char *v = expand(in, unquote(&in->mem, text));
    return v ? v : "";
}


typedef struct {
    const unsigned char *data;
    size_t size, sections, directory, directories;
    unsigned long headers;
    unsigned count, machine;
    int x64;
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
    "NDIS layer", "NDIS layer and HOSTCTL ndis6 on", "NDIS 5.1 adopt step",
    "NDIS 5.0 stub", "WinWDM class module", "NDIS 6 Route B",
    "NDIS 6.20 level (RDCCNG.SYS)"
};
static const char option_codes[] = "OVCDXASKBG";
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

/* The WDM 6.00 table WKN6.SYS binds: on 2000 x86 (installer/build_msvc.py,
 * group_wkn6) and XP and Server 2003 x86 (installer/build_x64.py, 'wkn6xp',
 * WKN6_TABLE) through ndis/wkn6xp2.c, on XP and Server 2003 x64 ('wkn6x64')
 * through ndis/wkn6w600.c; both over kernel/wdm600.c's Wk600Exports and
 * w120/wk600nt.c's supplement (InfWdm600Names). The usbd.sys names it
 * answers itself come from ndis/wkn6usbd.c WkN6UsbdOwn (InfWkn6UsbdNames). */

static int wkn6_table_name(const char *module, const char *name)
{
    size_t lo = 0, hi = COUNT(InfWdm600Names), mid;
    int cmp;
    if (!equal(module, "ntoskrnl.exe"))
        return 0;
    while (lo < hi) {
        mid = lo + (hi - lo) / 2;
        cmp = strcmp(InfWdm600Names[mid], name);
        if (!cmp)
            return 1;
        if (cmp < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

static void report_only(Run *r, const char *prefix, const char *detail)
{
    add(&r->report, prefix);
    ascii(&r->report, detail);
    add(&r->report, "\r\n");
}

static int route_b_name(const char *const *names, const char *name)
{
    for (; *names; ++names)
        if (!strcmp(*names, name))
            return 1;
    return 0;
}

static void import_name(Run *r, const File *image, const char *module, const char *name)
{
    char *key, *p;
    const char *option, *where;
    char code;
    r->source = 0;
    if (equal(module, "wdfldr.sys")) {
        module = "wdfldr.sys";
        name = "KMDF";
        code = r->os <= NT4 || (r->os >= XP && r->os < VISTA) ? 'W' :
               r->os < XP ? 'M' : 'N';
    } else if (image->route_b && ((Wk6IsNdisModule(module) && route_b_name(hcN6Layer, name)) ||
               (equal(module, "ntoskrnl.exe") && route_b_name(hcN6Local, name)) ||
               (equal(module, "hal.dll") && route_b_name(hcN6LocalHal, name)))) {
        /* Route B's layer, and the kernel forms its loader answers itself. */
        code = 'B';
    } else {
        code = classify(r, module, name);
        /* /WKN6: WKN6.SYS binds the image itself: ndis.sys names of its
         * NDIS 6 layer, ntoskrnl.exe names its WDM 6.00 table answers where
         * the system has none (ndis/wkn6load.c, resolveKernel), and the four
         * Windows 7 usbd.sys names it answers itself beside the system's
         * USBD.SYS (ndis/wkn6load.c resolveUsbd, then ndis/wkn6usbd.c
         * WkN6UsbdOwn). */
        if (r->wkn6 && code != 'N' &&
            ((Wk6IsNdisModule(module) && route_b_name(hcN6Layer, name)) ||
             wkn6_table_name(module, name) ||
             (equal(module, "usbd.sys") && route_b_name(InfWkn6UsbdNames, name))))
            code = 'L';
    }
    key = join(&r->mem, module, "!", name);
    if (!key)
        return;
    for (p = key; *p && *p != '!'; ++p)
        *p = (char)lower((unsigned char)*p);
    option = strchr(option_codes, code);
    where = code == 'M' ? "missing" : code == '-' ? "not checked" :
            code == 'W' ? "WinWDM by default" : code == 'L' ? "WKN6.SYS loader" :
            option ? "WinWDM with the " :
            r->source == 2 ? "the package" :
            r->source == 1 ? "native, the running system's export table" :
            "native, the target's table";
    logv(r, "import", image->path, " ", key, " ", where,
         option && code != 'M' && code != '-' ? option_text[option - option_codes] : "",
         (char *)NULL);
    if (get(&r->imports, key))
        return;
    if (!put(&r->mem, &r->imports, key, key))
        return;
    /* W23 on 9x: an import of a file the package renamed is not changed. */
    if (!InfConvTargets[r->os].nt && get(&r->short83, module) &&
        !equal(get(&r->short83, module), module))
        note(r, 1, "W23 an image imports a renamed file and is not changed: ", key);
    if (code == 'M' || code == '-') {
        ascii(&r->missing, key);
        add(&r->missing, "\r\n");
        report_only(r, code == 'M' ? "I8 missing: " : "I8 not checked: ", key);
    } else if (option) {
        add(&r->report, "I8 WinWDM option: ");
        ascii(&r->report, key);
        add(&r->report, " | ");
        line(&r->report, option_text[option - option_codes]);
        note(r, 1, "I8 WinWDM option required: ", key);
        if (code == 'A')
            r->adopt = 1;
    } else {
        report_only(r, code == 'N' ? "I2 native: " : code == 'L' ? "I2 WKN6.SYS loader: " :
                    "I2 WinWDM: ", key);
    }
}

static const char *basename_of(const char *s);

static int pe_imports_compatible(const Pe *p, WK6_RAW_IMPORT_VISITOR visit, void *context)
{
    unsigned long address, size, thunk, entry, high, module_rva, slot_address;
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
        slot_address = dword(d + 16);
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
            if (!visit(context, basename_of(module), name, ordinal, slot_address))
                return 0;
            n -= width;
            t += width;
            slot_address += (unsigned long)width;
        }
        if (n < width)
            return 0;
    }
    return 0;
}

typedef struct {
    Run *run;
    const File *image;
    int x64;
} ImportReport;

static int report_import(void *context, const char *module, const char *name,
                         unsigned ordinal, unsigned long iat)
{
    ImportReport *report = context;
    char ordinal_name[8];
    if (!name) {
        sprintf(ordinal_name, "#%u", ordinal);
        name = ordinal_name;
    }
    if (equal(module, "ndis.sys") && !strcmp(name, "NdisMRegisterMiniportDriver"))
        report->run->ndis6_import = 1;
    /* The WKN6 probe reads only the NDIS 6 marker: no image, no report. */
    if (!report->image)
        return 1;
    if (!report->x64 && iat && Wk6IsNdisModule(module) && !strcmp(name, "NdisMRegisterMiniport"))
        report->run->register_slot = iat;
    import_name(report->run, report->image, module, name);
    return 1;
}

static int pe_imports(Run *r, const Pe *p, const File *image)
{
    ImportReport report;
    WK6_IMPORT_CLASS kind;
    /* Keep the ordinary import report for PE32+ and for images outside
     * the stricter adoption contract, including images with delay imports. */
    report.run = r;
    report.image = image;
    report.x64 = p->x64;
    if (p->x64 || ((p->size >> 16) >> 16) != 0)
        return pe_imports_compatible(p, report_import, &report);
    kind = Wk6ClassifyRawImports(p->data, (unsigned long)p->size, NULL, NULL);
    if (kind == WK6_IMPORT_MALFORMED || kind == WK6_IMPORT_WRONG_ARCH ||
        kind == WK6_IMPORT_DELAY)
        return pe_imports_compatible(p, report_import, &report);
    Wk6ClassifyRawImports(p->data, (unsigned long)p->size, report_import, &report);
    return 1;
}

/* W16: a store of an immediate into memory (C6 byte, C7 dword, 66 C7
 * word) with a displacement form of the ModR/M byte. Returns its length and
 * fills the addressing bytes, the displacement and the immediate; 0 for
 * any other bytes. */
static size_t store(const unsigned char *b, size_t n, unsigned width,
                    unsigned *form, long *disp, unsigned long *imm)
{
    size_t at = width == 2 ? 1 : 0, pos, size;
    unsigned modrm, mod, rm, sib = 0;
    if (width == 2 && (n < 1 || b[0] != 0x66))
        return 0;
    if (n < at + 2 || b[at] != (width == 1 ? 0xC6 : 0xC7))
        return 0;
    modrm = b[at + 1];
    mod = modrm >> 6;
    rm = modrm & 7;
    if (mod == 3 || ((modrm >> 3) & 7))
        return 0;
    pos = at + 2;
    if (rm == 4) {
        if (n <= pos)
            return 0;
        sib = b[pos++];
    }
    size = mod == 1 ? 1 : mod == 2 ? 4 :
           (rm == 5 || (rm == 4 && (sib & 7) == 5)) ? 4 : 0;
    if (n < pos + size + width)
        return 0;
    *disp = size == 1 ? (long)(signed char)b[pos] :
            size == 4 ? (long)dword(b + pos) : 0;
    *imm = width == 1 ? b[pos + size] : width == 2 ? word(b + pos + size) :
           dword(b + pos + size);
    *form = (modrm << 8) | sib;
    return pos + size + width;
}

/* W16: the bytes before a call of NdisMRegisterMiniport set the
 * characteristics' MajorNdisVersion to 5 and MinorNdisVersion to 1 (the
 * structure's first two bytes, NDIS_MINIPORT_CHARACTERISTICS in the
 * Windows XP DDK's ndis.h): two byte stores to adjacent addresses of one
 * form, a word store of 0x0105, or a dword store of 0x00000105. */
#define REGISTER_WINDOW 1024

static int version_5(const unsigned char *b, size_t n, unsigned minor)
{
    size_t i, len, j, second;
    unsigned form, form2;
    long disp, disp2;
    unsigned long imm, imm2, both = ((unsigned long)minor << 8) | 5;
    for (i = 0; i < n; ++i) {
        if (store(b + i, n - i, 2, &form, &disp, &imm) && imm == both)
            return 1;
        if (store(b + i, n - i, 4, &form, &disp, &imm) && imm == both)
            return 1;
        len = store(b + i, n - i, 1, &form, &disp, &imm);
        if (!len || imm != 5)
            continue;
        for (j = i + len; j < n && j < i + len + 48; ++j) {
            second = store(b + j, n - j, 1, &form2, &disp2, &imm2);
            if (second && imm2 == minor && form2 == form && disp2 == disp + 1)
                return 1;
        }
    }
    return 0;
}

/* W16: 1 when a call of the import slot (FF 15, or a load of it into a
 * register, 8B with a disp32 ModR/M, or A1) has the 5.1 stores before it in
 * its executable section. A match is a possibility, not a proof: the
 * stores may belong to something else, and a 5.0 retry after a refusal is
 * not looked for, so the report is advice. */
static int registers_51(const Pe *p, unsigned long slot)
{
    const unsigned char *s, *code;
    unsigned long base, target, length, raw, flags;
    size_t k, from;
    unsigned i;
    int five_one = 0;
    const unsigned char *opt = span(p, dword(p->data + 60) + 24, 32);
    if (!opt)
        return 0;
    base = dword(opt + 28);
    target = (base + slot) & 0xffffffffUL;
    for (i = 0; i < p->count; ++i) {
        s = p->data + p->sections + 40 * i;
        flags = dword(s + 36);
        length = dword(s + 16);
        raw = dword(s + 20);
        code = span(p, raw, length);
        if (!(flags & 0x20000020UL) || !code || length < 6)
            continue;
        for (k = 0; k + 6 <= length; ++k) {
            if (!(code[k] == 0xA1 && dword(code + k + 1) == target) &&
                (dword(code + k + 2) != target ||
                 !((code[k] == 0xFF && code[k + 1] == 0x15) ||
                   (code[k] == 0x8B && (code[k + 1] & 0xC7) == 0x05))))
                continue;
            from = k > REGISTER_WINDOW ? k - REGISTER_WINDOW : 0;
            if (version_5(code + from, k - from, 1))
                five_one = 1;
        }
    }
    return five_one;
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
    f->route_b = 0;
    f->image = ends(rel, ".sys") ? 1 : ends(rel, ".dll") ? 2 : 0;
    f->next = NULL;
    *r->last = f;
    r->last = &f->next;
    if (from_io && (ends(rel, ".sys") || ends(rel, ".dll") ||
                    ends(rel, ".exe") || ends(rel, ".vxd")))
        put(&r->mem, &r->modules, basename_of(f->path), f);
    return f;
}

#define WKN6_PREFIX "rdcwkn6_"
#define WKN6_BINARY "WKN6.SYS"

static int wkn6_loader_leaf(const char *leaf)
{
    size_t i;
    int ch;
    if (strlen(leaf) != 12 || !starts(leaf, "W6") || !equal(leaf + 8, ".SYS"))
        return 0;
    for (i = 2; i < 8; ++i) {
        ch = lower((unsigned char)leaf[i]);
        if ((ch < '0' || ch > '9') && (ch < 'a' || ch > 'v'))
            return 0;
    }
    return 1;
}

static int wkn6_reserved(const char *leaf)
{
    return equal(leaf, WKN6_BINARY) || starts(leaf, WKN6_PREFIX) != NULL ||
           wkn6_loader_leaf(leaf);
}

/* x86 WKN6 keeps the vendor's KMDF closure. On XP x64 and Server 2003 x64
 * the WPA child Setup places the amd64 pair WKN6.SYS binds through, and
 * Microsoft's coinstaller fails the device install beside that pair with
 * 0xF00D (record 0117, section 9.4), so the framework pieces go by rule W14
 * as in a native conversion for a system before Vista. */
static int wkn6_keeps_kmdf(const Run *r)
{
    return r->wkn6 && !r->x64;
}

static int wkn6_refuse_run(Run *r, const char *reason, const char *name)
{
    const char *detail;
    if (!r->refusal) {
        detail = join(&r->mem, reason, "", name);
        r->refusal = detail ? join(&r->mem, detail, "", "\r\n") : NULL;
    }
    note(r, 1, reason, name);
    return 0;
}

static int wkn6_refuse(Inf *in, const char *reason, const char *name)
{
    return wkn6_refuse_run(in->run, reason, name);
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
    if (r->wkn6 && (wkn6_reserved(basename_of(rel)) || get(&r->renamed, rel))) {
        wkn6_refuse(in, "WKN6 reserved package file: ", rel);
        return NULL;
    }
    if (f)
        return f;
    rc = read_inside(r, &in->mem, rel, &data, &size);
    if (!rc && compressed && (n = strlen(rel)) != 0) {
        other = slice(&in->mem, rel, n);
        if (!other)
            return NULL;
        other[n - 1] = '_';
        f = get(&r->files, other);
        if (f)
            return f;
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
    if (src != rel && (ends(rel, ".sys") || ends(rel, ".dll")))
        note(r, 1, "I1 compressed image not checked: ", src);
    return f;
}

/* W23 on 9x: SETUPX, the 16-bit setup engine of 95, 98 and Me, opens a
 * source file by its 8.3 name only; a long name is never found and Setup
 * asks for the disk (docs/testing/kmdf-9x-readings.md, kmdf-9x-net-98se-1
 * to 4; the autoadopt readings of rtump62x86.cat, rtump62x86.sys and
 * RtNicProp32.dll). Every long file name the INF copies, lists as a source
 * or names as its catalog or service image is given an 8.3 name: the file is
 * written under it and every line naming the file names it so. */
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

/* A name route B keeps for itself (route_b_leaf) or another reserved
 * form an 8.3 name is not to take. */
static int short_reserved(const char *name)
{
    static const char *const devices[] = { "CON", "PRN", "AUX", "NUL", "CLOCK$" };
    const char *digits = starts(name, "WK6R"), *dot = strchr(name, '.');
    size_t base = dot ? (size_t)(dot - name) : strlen(name), i;
    /* A DOS device name opens the device, whatever the extension. */
    for (i = 0; i < COUNT(devices); ++i)
        if (base == strlen(devices[i]) && starts(name, devices[i]))
            return 1;
    if (base == 4 && (starts(name, "COM") || starts(name, "LPT")) && name[3] >= '1' && name[3] <= '9')
        return 1;
    if (!digits)
        digits = starts(name, "WK51");
    if (equal(name, "WKN6R.SYS") || equal(name, "WKN51R.SYS") || equal(name, "WKN6ADPT.DLL") ||
        equal(name, "WKN6A32.DLL"))
        return 1;
    return digits && strlen(name) == 12 && equal(digits + 4, ".SYS");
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
static int tag_cabinet(Inf *in, Line *disk, const char *diskpath, const char **shown)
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
        if (in->probe || in->wkn6_probe) {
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
        if (in->run->wkn6 && !in->probe)
            return wkn6_refuse(in, "WKN6 invalid copy source: ", name);
        if (!in->probe)
            note(in->run, 1, "P3 refused source path: ", name);
        return 0;
    }
    /* A disk whose tag is a cabinet ships the file from the cabinet: the
     * probe cannot read the member, so the image is not checked. A refused
     * tag path leaves the loose file, for the package and the probe. */
    result = disk ? tag_cabinet(in, disk, diskpath, &tagpath) : 0;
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
        note(in->run, 1, "P3 refused tag path: ", tagpath);
    } else if (result > 0) {
        if (in->run->wkn6)
            return wkn6_refuse(in, "WKN6 cannot check cabinet members: ", tagpath);
        note(in->run, 1, "P3 cabinet images not checked: ", tagpath);
        return 1;
    }
    media = copy_file(in, rel, 1, 0);
    if (media)
        put(&in->mem, &in->requested, name, media);
    if (selected)
        *selected = media;
    if (!media && in->run->wkn6)
        return wkn6_refuse(in, "WKN6 cannot resolve selected copy source: ", name);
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

/* 1 when the comma-separated list holds the name, without regard to case. */
static int in_list(const char *list, const char *name)
{
    size_t n = strlen(name), k;
    const char *p = list, *end;
    for (;;) {
        while (whitespace(*p))
            ++p;
        end = strchr(p, ',');
        k = end ? (size_t)(end - p) : strlen(p);
        while (k && whitespace(p[k - 1]))
            --k;
        if (k == n) {
            size_t i;
            for (i = 0; i < n && lower((unsigned char)p[i]) == lower((unsigned char)name[i]); ++i)
                ;
            if (i == n)
                return 1;
        }
        if (!end)
            return 0;
        p = end + 1;
    }
}

/* W9: 1 when the install section's LowerRange is the wanted medium alone,
 * 2 when it names it among others (the Windows XP wireless miniports'
 * "ethernet,wifimon": an NDIS 5 wireless miniport presents itself to the
 * protocols as Ethernet, the other names being interfaces of their own
 * that the 9x systems have no protocol for), 0 otherwise. */
static int registry_ethernet(Inf *in, Section *s, const char *wanted)
{
    Line *l, *reg;
    Section *target;
    size_t i;
    const char *range = NULL, *flags;
    char *end;
    unsigned long type;
    /* touched: the INF writes or deletes the value at all; known: whether
     * the value is there after the lines so far does not depend on the
     * registry; present: it is there; text: its string is range. */
    int touched = 0, known = 0, present = 0, text = 0;
    /* The effective value: the last write in AddReg order (the sections of
     * each AddReg line in order, then their lines). Only a string written
     * under HKR is read; any other write of the value makes it unknown. */
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 0;
        if (!equal(l->key, "AddReg"))
            continue;
        for (i = 0; i < l->count; ++i) {
            target = section(in, value(in, l->fields[i]));
            for (reg = target ? target->first : NULL; reg; reg = reg->next) {
                if (!split(in, reg))
                    return 0;
                if (!equal(value(in, field(reg, 1)), "Ndi\\Interfaces") ||
                    !equal(value(in, field(reg, 2)), "LowerRange"))
                    continue;
                flags = value(in, field(reg, 3));
                type = *flags ? strtoul(flags, &end, 0) : 0;
                /* A key-only line writes no value under any root. */
                if (!(*flags && *end) && (type & 0x2010UL))
                    continue;
                if (!equal(value(in, field(reg, 0)), "HKR") || (*flags && *end)) {
                    touched = 1;
                    known = 0;
                    continue;
                }
                /* The operation flags (Windows 2000 DDK setupapi.h,
                 * FLG_ADDREG_*), in AddReg order: KEYONLY (0x10) and
                 * KEYONLY_COMMON (0x2000) write no value; DELVAL (0x4)
                 * deletes it; NOCLOBBER (0x2) writes only when the value is
                 * absent and OVERWRITEONLY (0x20) only when it is present,
                 * which the INF decides only once its earlier lines have
                 * decided whether the value is there; otherwise it depends
                 * on the registry. A line these flags skip writes nothing,
                 * whatever its type and data. */
                if (type & 0x2010UL)
                    continue;
                touched = 1;
                if (type & 0x4UL) {
                    known = 1;
                    present = 0;
                    range = NULL;
                    continue;
                }
                if (type & 0x22UL) {
                    if (!known)
                        continue;
                    if ((type & 0x2UL) ? present : !present)
                        continue;
                }
                known = 1;
                present = 1;
                if (((type & 0xffff0001UL) != 0 && (type & 0xffff0001UL) != 0x00020000UL) ||
                    (type & 0x8UL) || reg->count < 5) {
                    /* There, but not a string read here. */
                    text = 0;
                    range = NULL;
                    continue;
                }
                text = 1;
                range = value(in, field(reg, 4));
            }
        }
    }
    if (!touched)
        return 0;
    if (!known || (present && !text))
        return 3;
    if (!present || !range || !in_list(range, wanted))
        return 0;
    return equal(range, wanted) ? 1 : 2;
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
#define SETUPX_DEVICE_ADVICE \
    " Choose fewer devices (pick them in the device list of RDC INF Converter, " \
    "or use /device: or /model: with INFCONVC) and convert again.\r\n"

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

/* W19: reserve NAME as written (W17) and as SETUPX reads that, without
 * regard to case. */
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

/* W19: the name of a section the conversion adds (W9's loader and network
 * sections, W20's joined sections): DP and 8 hex digits of a hash of the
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

/* W9 on 9x: the loader section's name is given on the converted INF
 * (settle_9x); until then a mark stands in its place: the byte 0xFF, a
 * number and 0xFF. Nothing else a 9x conversion writes has a byte over
 * 0x7F (W17 writes every line in plain ASCII). */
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

/* W9 on 9x: the loader section named REG_NAME that serves S and, for an
 * Ethernet adapter, the empty network install section named NDI_NAME
 * (NULL otherwise), written at the end of OUT, the converted INF. */
static int w9_loader(Inf *in, Section *s, const char *reg_name, const char *ndi_name,
                     const char *digest, int ndis5, Buffer *out)
{
    Run *r = in->run;
    const char *entry, *image, *service;
    Section section_reg, *reg = &section_reg;
    const char *rule = r->os == W95 ? "W9a" : "W9";
    size_t i;
    int ok;
    in->current = NULL;
    memset(reg, 0, sizeof(*reg));
    reg->name = reg->output = reg_name;
    reg->last = &reg->first;
    image = inf_literal(in, s->w9_image);
    service = inf_literal(in, s->w9_service);
    if (!image || !service)
        return 0;
    if (!in->net || r->os == W95) {
        entry = r->os == W95 ? "HKR,,DevLoader,,*WDMKIT" : "HKR,,DevLoader,,*ntkern";
        out_line(in, reg, entry);
        change(in, rule, reg, NULL, entry, "9x loader");
        entry = join(&in->mem, "HKR,,NTMPDriver,,", "", image);
        out_line(in, reg, entry);
        change(in, rule, reg, NULL, entry, "driver image");
        goto written;
    }
    entry = join(&in->mem, "HKR,,DeviceVxDs,,", "", image);
    out_line(in, reg, "HKR,,DevLoader,,*ndis");
    change(in, rule, reg, NULL, "HKR,,DevLoader,,*ndis", "system network loader");
    out_line(in, reg, entry);
    change(in, rule, reg, NULL, entry, "miniport image");
    if (digest) {
        entry = "HKR,Ndi,NdiInstaller,,\"WKN6ADPT.DLL,WkN6AdoptNdi\"";
        out_line(in, reg, entry);
        change(in, ndis5 ? "W25" : rule, reg, NULL, entry,
               ndis5 ? "NDIS 5 NetDi installer: adoption through WKN51R.SYS" : "NDIS 6 NetDi installer");
        entry = join(&in->mem, ndis5 ? "HKR,Ndi,WkN51Adopt,,\"" : "HKR,Ndi,WkN6Adopt,,\"", digest, "\"");
        out_line(in, reg, entry);
        change(in, ndis5 ? "W25" : rule, reg, NULL, entry, "selected miniport SHA-256");
    }
    entry = join(&in->mem, "HKR,NDIS,LogDriverName,,", "", service);
    out_line(in, reg, entry);
    change(in, rule, reg, NULL, entry, "miniport service");
    out_line(in, reg, "HKR,NDIS,MajorNdisVersion,1,05");
    change(in, rule, reg, NULL, "HKR,NDIS,MajorNdisVersion,1,05", "native NDIS level");
    out_line(in, reg, "HKR,NDIS,MinorNdisVersion,1,00");
    change(in, rule, reg, NULL, "HKR,NDIS,MinorNdisVersion,1,00", "native NDIS level");
    if (s->device_id && *s->device_id && !strchr(s->device_id, '"')) {
        /* The 9x network class installer ties the adapter to its INF entry by Ndi\DeviceID. */
        entry = join(&in->mem, "HKR,Ndi,DeviceID,,\"", s->device_id, "\"");
        if (entry) {
            out_line(in, reg, entry);
            change(in, rule, reg, NULL, entry, "network device ID");
        }
    }
    if (!ndi_name) {
        note(r, 1, "W9 network medium retained: ", s->name);
    } else {
        const char *const ranges[] = {
            "HKR,Ndi\\Interfaces,DefUpper,,ndis3",
            "HKR,Ndi\\Interfaces,UpperRange,,\"ndis3,ndis4,ndis5\"",
            "HKR,Ndi\\Interfaces,DefLower,,ethernet",
            "HKR,Ndi\\Interfaces,LowerRange,,ethernet"
        };
        if (s->ethernet == 2)
            note(r, 0, "W9 LowerRange names Ethernet among other interfaces; "
                 "the Ethernet interfaces are written: ", s->name);
        for (i = 0; i < COUNT(ranges); ++i) {
            out_line(in, reg, ranges[i]);
            change(in, rule, reg, NULL, ranges[i], "Ethernet interfaces");
        }
        for (i = 3; i <= 5; ++i) {
            char base[40];
            sprintf(base, "HKR,Ndi\\Install,ndis%u,,", (unsigned)i);
            entry = join(&in->mem, base, "", ndi_name);
            out_line(in, reg, entry);
            change(in, rule, reg, NULL, entry, "Ethernet install interface");
        }
    }
written:
    add(out, "\r\n[");
    add(out, reg_name);
    line(out, "]");
    if (reg->rewrite.n)
        append(out, reg->rewrite.s, reg->rewrite.n);
    if (ndi_name) {
        add(out, "\r\n[");
        add(out, ndi_name);
        line(out, "]");
    }
    ok = !reg->rewrite.failed && !out->failed;
    free(reg->rewrite.s);
    return ok;
}

static void service_info(Inf *in, Section *s, Section *services)
{
    Line *l, *b, *binary = NULL;
    const char *service, *image, *command;
    unsigned candidates = 0, associated = 0;
    int primary = 0, selected_duplicate = 0, is_primary;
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
        associated += is_primary;
        if (!b)
            continue;
        ++candidates;
        if (!binary || (!primary && is_primary)) {
            binary = b;
            service = value(in, field(l, 0));
            primary = is_primary;
            if (InfConvTargets[r->os].nt && primary)
                break;
            selected_duplicate = 0;
            for (b = b->next; b; b = b->next) {
                if (!split(in, b))
                    return;
                if (equal(b->key, "ServiceBinary"))
                    selected_duplicate = 1;
            }
        }
    }
    if (!binary)
        return;
    image = basename_of(value(in, field(binary, 0)));
    if (!*image)
        return;
    if (!InfConvTargets[r->os].nt) {
        s->w9_service = service;
        /* W23: the image as the converted copy list names it. */
        s->w9_image = short83(r, image);
        s->w9_ambiguous = selected_duplicate || associated > 1 ||
                          (!primary && (candidates > 1 || associated));
    } else if (r->os <= NT4) {
        command = join(&in->mem, "HOSTCTL install", " ", service);
        if (command)
            command = join(&in->mem, command, " ", image);
        if (command)
            command = join(&in->mem, command, " /inf ", in->inf);
        /* Every install section of one INF names the same service and image:
         * the steps are given once per INF, not once per section. */
        if (command && r->report.s && r->report.n && strstr(r->report.s, command))
            return;
        note(r, 0, "W16 ", command);
        if (in->net) {
            note(r, 0, "W16 NDIS: ", "install the WinWDM NDIS component.");
            note(r, 0, "W16 NDIS: ", r->os == NT4 ?
                 "Open Control Panel, Network, Adapters, Add, Have Disk." :
                 "Open Control Panel, Network, Add Adapter, Other.");
            note(r, 0, "W16 NDIS: ", "Give the kit's NDIS folder, select the WINWDM network adapter "
                 "for this NT version, bind TCP/IP, configure its address or DHCP, and restart.");
        }
    }
}

static int sibling_drop(Run *r, size_t index)
{
    if (r->os < W10 && index >= 7)
        return 13;
    if (!InfConvTargets[r->os].nt && index <= 4)
        return 8;
    if (r->os < VISTA && index == 4 && !wkn6_keeps_kmdf(r))
        return 14;
    return 0;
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
    s->ethernet = in->net ? registry_ethernet(in, s, "ethernet") : 0;
    if (s->ethernet == 3) {
        s->ethernet = 0;
        if (!InfConvTargets[r->os].nt)
            note(r, 1, "W9 the effective LowerRange cannot be determined (not one string "
                 "written under HKR); the INF's own values are kept: ", s->name);
    }
    if (!InfConvTargets[r->os].nt && !equal(s->name, base) && !ends(s->name, ".Win")) {
        s->output = base;
        change(in, "S6", s, s->name, s->output, "9x install section name");
    }
    enqueue(in, s, OTHER);
    if (r->wkn6)
        s->wkn6_directives = 1;
    for (i = 0; i < COUNT(siblings); ++i) {
        extra = decorated(in, s->name, siblings[i]);
        if (!extra)
            continue;
        if (!i)
            service_info(in, s, extra);
        drop = sibling_drop(r, i);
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
        if (r->wkn6)
            extra->wkn6_directives = 1;
    }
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
                    if (r->wkn6 && !r->list_devices)
                        return wkn6_refuse(in, "WKN6 missing selected install section: ", text);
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
                if (!install->device_id && model->count > 1)
                    install->device_id = value(in, model->fields[1]);
                install_closure(in, install, text);
                in->current = model;
                out_line(in, chosen, model->raw);
                ++in->models;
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
        if (in->net && in->run->os != W95) {
            result = field_replace(in, l, 0, "11");
        } else if (l->count > 1 && *field(l, 1)) {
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

static const char *registry_line(Inf *in, Section *s, Line *l)
{
    const char *flags = value(in, field(l, 3));
    const char *subkey = value(in, field(l, 1));
    const char *result;
    unsigned long type, number;
    char flag_text[12], bytes[12];
    const char *fields[5];
    char *end;
    size_t i;
    /* The device's own Ndi key's Service value (HKR) stays: the miniport
     * may read it as its own configuration (the Windows 7 RTL8157 driver
     * returns from its initialization with no adapter without it; record
     * 0123). */
    if (in->run->os == W95 && in->net &&
        (equal(subkey, "Ndi") || starts(subkey, "Ndi\\")) &&
        !(equal(value(in, field(l, 0)), "HKR") && equal(subkey, "Ndi") &&
          equal(value(in, field(l, 2)), "Service"))) {
        if (!starts(subkey, "Ndi\\params") ||
            (subkey[10] && subkey[10] != '\\')) {
            change(in, "W9a", s, l->raw, NULL, "network setup binds the WinWDM child");
            return NULL;
        }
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
        number = strtoul(value(in, field(l, 4)), &end, 0);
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

static const char *include_line(Inf *in, Section *s, Line *l, int needs)
{
    const char **fields;
    const char *name, *result;
    size_t i, n = 0;
    int changed = 0, os = in->run->os;
    fields = allocate(&in->mem, l->count * sizeof(*fields));
    if (!fields)
        return NULL;
    for (i = 0; i < l->count; ++i) {
        name = value(in, l->fields[i]);
        fields[n] = l->fields[i];
        if ((in->run->wkn6 || !InfConvTargets[os].nt) &&
            (needs ? virtual_wifi_need(name) && !section(in, name) &&
                     includes(in, s, "netvwifibus.inf") :
                     equal(name, "netvwifibus.inf") && !other_virtual_wifi_needs(in, s))) {
            changed = 1;
            continue;
        }
        if (!needs) {
            if (equal(name, "machine.inf") && os < VISTA && !other_machine_needs(in, s)) {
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
        } else if (equal(name, "PciASPMOptOut") && includes(in, s, "machine.inf")) {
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
    if (os < VISTA && !wkn6_keeps_kmdf(in->run) &&
        (equal(key, "KmdfService") || equal(key, "KmdfLibraryVersion")))
        return "W14";
    if (os < VISTA && !wkn6_keeps_kmdf(in->run) && s->kind == COPYLIST &&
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

static int intel_page_registration(Inf *in, const char *list, const char *key,
                                   const char *provider)
{
    Section *s = section(in, list);
    Line *l = s ? s->first : NULL;
    return l && !l->next && split(in, l) && l->count == 5 &&
           equal(value(in, field(l, 0)), "HKR") && !*value(in, field(l, 1)) &&
           equal(value(in, field(l, 2)), key) && equal(value(in, field(l, 4)), provider);
}

static const char *const intel_page_dlls[] = {"NETw4c32.dll", "NETw4r32.dll"};

static int intel_page_copy(Inf *in, Line *l, const char *file)
{
    return split(in, l) && !*l->key && l->count == 4 &&
           equal(value(in, field(l, 0)), file) && !*value(in, field(l, 1)) &&
           !*value(in, field(l, 2)) && equal(value(in, field(l, 3)), "2");
}

/* The Intel W2K property-page list includes its resource DLL. Match both
 * registrations and the complete copy list before treating it as UI-only. */
static int intel_page_files(Inf *in, Section *list)
{
    Line *a = list->first, *b = a ? a->next : NULL;
    return in->run->os >= W98SE && in->run->os <= ME &&
           equal(list->name, "CopyFiles_NCPA32") && b && !b->next &&
           intel_page_copy(in, a, intel_page_dlls[0]) && intel_page_copy(in, b, intel_page_dlls[1]) &&
           intel_page_registration(in, "Reg_CoInstaller32", "CoInstallers32",
                                   "NETw4c32.dll,ClassCoInstallerEntryPoint") &&
           intel_page_registration(in, "Reg_NCPA32", "EnumPropPages32",
                                   "NETw4c32.dll,AddWirelessPPToNCPA");
}

static const char *copyfiles_line(Inf *in, Section *s, Line *l)
{
    size_t i, n = 0;
    const char **fields, *name, *result, *short_name;
    Section *list;
    File *media;
    int renamed = 0;
    int omitted_page = 0, omitted_framework = 0;
    fields = allocate(&in->mem, l->count * sizeof(*fields));
    if (!fields)
        return NULL;
    for (i = 0; i < l->count; ++i) {
        name = copy_item(in, field(l, i));
        fields[n] = l->fields[i];
        if (*name == '@') {
            if (in->run->os < VISTA && !wkn6_keeps_kmdf(in->run) && wdf_coinstaller(name + 1)) {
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
                if (intel_page_files(in, list)) {
                    omitted_page = list->omitted_copy = 1;
                    continue;
                }
                enqueue(in, list, COPYLIST);
            }
        }
        ++n;
    }
    if (n == l->count && !renamed)
        return l->raw;
    result = n ? with_fields(in, l->key, fields, n) : NULL;
    if (omitted_page)
        change(in, "W22", s, l->raw, result, "Intel Windows 2000 property page files omitted");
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
        if (!*name || !matching_section(in, name))
            continue;
        target = section(in, name);
        if (!target || target->model_declared || target == s)
            continue;
        enqueue(in, target, kind);
    }
}

static Line *folder_line(Inf *e, const char *list);

/* Use the original patch as the source so the alias is made by Setup. */
static Line *patch_alias_row(Inf *in, Section *s)
{
    Line *dir, *l, *patch = NULL;
    const char *dest, *source;
    if (!in->net || (in->run->os != W98SE && in->run->os != ME))
        return NULL;
    dir = folder_line(in, s->name);
    if (!dir)
        dir = folder_line(in, "DefaultDestDir");
    if (!dir || !equal(value(in, field(dir, 0)), "12"))
        return NULL;
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return NULL;
        dest = value(in, field(l, 0));
        if (equal(dest, "PAT7662.BIN"))
            return NULL;
        if (!patch && equal(dest, "Patch_7662.bin")) {
            source = value(in, field(l, 1));
            if (!*source || equal(source, dest))
                patch = l;
        }
    }
    return patch;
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
    if (media && (sys || ends(dest, ".dll")) && !equal(dest, basename_of(media->path))) {
        if (!ends(media->path, "_") && media->image != 1)
            media->image = sys ? 1 : 2;
        key = slice(&in->run->mem, dest, strlen(dest));
        put(&in->run->mem, &in->run->modules, key, media);
    }
    return text;
}

static Line *catalog_line(Inf *in, Section *s)
{
    Line *l = NULL;
    if (InfConvTargets[in->run->os].nt) {
        l = lookup(in, s, in->run->x64 ? "CatalogFile.NTamd64" : "CatalogFile.NTx86");
        if (!l)
            l = lookup(in, s, "CatalogFile.NT");
    }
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
        if (l != catalog) {
            change(in, "P4", s, l->raw, NULL, "catalog does not apply to target");
            return NULL;
        }
        copy_named(in, value(in, field(l, 0)), 1);
        note(r, 0, "W18 catalog no longer matches converted INF: ", value(in, field(l, 0)));
        /* W23 on 9x: the catalog, which SETUPX copies too, by its 8.3 name. */
        out = fields83(in, l, 0, 0);
        if (out && out != l->raw) {
            const char *rel = media_path(in, "", "", value(in, field(l, 0)));
            rename83(in, rel ? get(&r->files, rel) : NULL, short83(r, value(in, field(l, 0))));
            change(in, "W23", s, l->raw, out, "8.3 names for the 9x setup engine");
        }
    } else if (in->net && r->os == W95 && equal(l->key, "Class")) {
        out = "Class = System";
        change(in, "W9a", s, l->raw, out, "network setup binds the WinWDM child");
    } else if (in->net && r->os == W95 && equal(l->key, "ClassGuid")) {
        out = "ClassGuid = {4D36E97D-E325-11CE-BFC1-08002BE10318}";
        change(in, "W9a", s, l->raw, out, "System class GUID");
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

static void rewrite(Inf *in, Section *s)
{
    Line *l, *catalog = NULL, *addreg = NULL, *patch = NULL, edited;
    Run *r = in->run;
    const char *text, *rule, *item;
    const char *const system_guid = "ClassGuid = {4D36E97D-E325-11CE-BFC1-08002BE10318}";
    size_t i;
    if (s->kind == MODELS || s->kind == MANUFACTURER)
        return;
    if (s->kind == VERSION)
        catalog = catalog_line(in, s);
    if (s->kind == COPYLIST)
        patch = patch_alias_row(in, s);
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
            out_line(in, s, s->kind == STRINGS ? dir_tokens(in, s, l->raw) : l->raw);
            continue;
        }
        if (!split(in, l))
            break;
        rule = drop_rule(in, s, l);
        if (rule) {
            change(in, rule, s, l->raw, NULL, "target setup route");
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
            if (r->os < VISTA && !wkn6_keeps_kmdf(r))
                text = coinstaller_reg(in, s, l, text);
            break;
        case DELREG:
            break;
        case COPYLIST:
            text = copy_list_line(in, s, l);
            break;
        default:
            if (equal(l->key, "Include") || equal(l->key, "Needs"))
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
            if (l == patch) {
                /* The source is the patch as the conversion ships it (rule W23 may have
                 * given it its 8.3 name), so Setup makes the alias from that file. */
                const char *comma = strchr(text, ',');
                size_t n = comma ? (size_t)(comma - text) : strlen(text);
                char *source = allocate(&in->mem, n + 1);
                const char *alias;
                if (!source)
                    return;
                memcpy(source, text, n);
                source[n] = 0;
                alias = join(&in->mem, "PAT7662.BIN,", "", source);
                out_line(in, s, alias);
                change(in, "W24", s, l->raw, alias,
                       "8.3 copy of the patch for route B's native NdisOpenFile (record 0136)");
            }
        }
    }
    if (s->loader && !addreg) {
        later(in, r->os == W95 ? "W9a" : "W9", s, NULL,
              join(&in->mem, "AddReg", " = ", s->loader), "9x loader registration");
        out_loader(in, s, "AddReg", " = ");
    }
    if (s->kind == VERSION && r->os == W95 && in->net && !lookup(in, s, "ClassGuid")) {
        out_line(in, s, system_guid);
        change(in, "W9a", s, NULL, system_guid, "System class GUID");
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
 * there (seen), and whether it is named anywhere else (stray). */
typedef struct {
    const char *name, *where, *key;
    unsigned long refs, seen;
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
    return !e->mem.failed;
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

typedef struct {
    Inf *in;
    const char *leaf, *loader;
    File *image;
    WK6_IMPORT_CLASS kind;
    Map visited;
    unsigned copies;
    int uncertain, ndis6_uncertain, shadowed;
    /* W25 (record 0148): the image is an NT-form NDIS 5 miniport (ndis5),
     * or one whose buffer form its imports leave open (ambiguous). KEPT: a
     * vendor 9x install section, whose own DeviceVxDs and NTMPDriver are
     * the binding; COLLECT: its first pass, reading only that binding. */
    int ndis5, ambiguous, kept, collect, ndis_loader;
    /* KEPT: the binding writes DeviceVxDs (NTMPDriver alone is not one). */
    int vxds;
} NetInstall;

/* W25: what the imports say of an NDIS 5 miniport's buffer form, by record
 * 0129, section 2's signature: NdisAllocateBuffer with IoFreeMdl and no
 * NdisFreeBuffer is the NT form; NdisAllocateBuffer with neither free or
 * with both, or NdisCopyBuffer alone with no native free, cannot be told. */
typedef struct {
    int registers, modern, allocate, native_free, io_free, copy;
} Ndis5Form;

static int ndis5_visit(void *context, const char *module, const char *name,
                       unsigned ordinal, unsigned long iat)
{
    Ndis5Form *f = context;
    (void)ordinal;
    (void)iat;
    if (!name)
        return 1;
    if (Wk6IsNdisModule(module)) {
        f->registers |= !strcmp(name, "NdisMRegisterMiniport");
        f->modern |= !strcmp(name, "NdisMRegisterMiniportDriver");
        f->allocate |= !strcmp(name, "NdisAllocateBuffer");
        f->native_free |= !strcmp(name, "NdisFreeBuffer");
        f->copy |= !strcmp(name, "NdisCopyBuffer");
    } else if (equal(module, "ntoskrnl.exe")) {
        f->io_free |= !strcmp(name, "IoFreeMdl");
    }
    return 1;
}

/* 1: an NT-form NDIS 5 miniport; 2: an NDIS 5 miniport whose form cannot
 * be told; 0: anything else. The import table is read whatever the delay
 * imports or ordinals, which the adoption refuses afterwards. */
static int ndis5_form(const File *image)
{
    Pe pe;
    Ndis5Form f;
    memset(&f, 0, sizeof(f));
    if (!pe_open(&pe, image->data, image->size) || pe.x64)
        return 0;
    pe_imports_compatible(&pe, ndis5_visit, &f);
    if (!f.registers || f.modern)
        return 0;
    if (f.allocate && f.io_free && !f.native_free)
        return 1;
    return (f.allocate && (!f.native_free || f.io_free)) ||
           (f.copy && !f.allocate && !f.native_free) ? 2 : 0;
}

static int ndis6_copy_folder(Inf *written, const char *list)
{
    Line *d = list ? folder_line(written, list) : NULL;
    const char *id, *subdir;
    if (!d)
        d = folder_line(written, "DefaultDestDir");
    if (!d)
        return 0;
    id = value(written, field(d, 0));
    subdir = value(written, field(d, 1));
    return (equal(id, "11") && !*subdir) ||
           (written->run->os == W95 && equal(id, "10") &&
            equal(subdir, "system32\\drivers"));
}

static int route_b_import(void *context, const char *module, const char *name,
                          unsigned ordinal, unsigned long iat);

static int find_ndis6_marker(void *context, const char *module, const char *name,
                             unsigned ordinal, unsigned long iat)
{
    int *found = context;
    (void)ordinal;
    (void)iat;
    if (name && Wk6IsNdisModule(module) && Wk6IsRegistrationName(name, strlen(name) + 1))
        *found = 1;
    return !*found;
}

static void ndis6_copy(Inf *written, NetInstall *net, const char *list,
                       const char *dest, const char *source)
{
    File *image;
    WK6_IMPORT_CLASS kind;
    Pe pe;
    int found = 0;
    if (written->run->os != W95 && equal(dest, "WKN6ADPT.DLL"))
        net->shadowed = 1;
    if (!equal(dest, net->leaf))
        return;
    ++net->copies;
    image = get(&net->in->requested, source);
    if (!ndis6_copy_folder(written, list) || !image)
        net->uncertain = 1;
    if (!image || ((image->size >> 16) >> 16) != 0)
        return;
    kind = Wk6ClassifyRawImports(image->data, (unsigned long)image->size, NULL, NULL);
    if (kind == WK6_IMPORT_NDIS6 && written->run->os != W95)
        kind = Wk6ClassifyRawImports(image->data, (unsigned long)image->size, route_b_import, NULL);
    if (written->run->os == W95 && kind != WK6_IMPORT_NDIS6 &&
        kind != WK6_IMPORT_OTHER && kind != WK6_IMPORT_LEGACY &&
        pe_open(&pe, image->data, image->size))
        pe_imports_compatible(&pe, find_ndis6_marker, &found);
    if (kind == WK6_IMPORT_NDIS6 || kind == WK6_IMPORT_VISITOR_REFUSED || found) {
        net->image = image;
        net->kind = kind;
    } else if (written->run->os == W98SE || written->run->os == ME) {
        int form = ndis5_form(image);
        if (form == 1) {
            net->image = image;
            net->kind = kind;
            net->ndis5 = 1;
        }
        net->ambiguous |= form == 2;
    }
}

/* The generated values belong only to this device's software key.
 * An absolute write to a Net class key cannot be bound to this instance. */
static int ndis6_shadow(Inf *written, Line *l, int deleting)
{
    const char *root = value(written, field(l, 0));
    const char *subkey = value(written, field(l, 1));
    const char *name = value(written, field(l, 2));
    int w95 = written->run->os == W95;
    if (equal(root, "HKLM"))
        return starts(subkey, "System\\CurrentControlSet\\Services\\Class\\Net\\") != NULL;
    if (!equal(root, "HKR"))
        return 0;
    if (!*subkey)
        return (deleting && !*name) || equal(name, "DevLoader") ||
               equal(name, "NTMPDriver") || (!w95 && equal(name, "DeviceVxDs"));
    return !w95 && equal(subkey, "Ndi") &&
           ((deleting && !*name) || equal(name, "NdiInstaller") || equal(name, "WkN6Adopt") ||
            equal(name, "WkN51Adopt"));
}

/* W25 on a kept vendor 9x install section: its own HKR binding values are
 * read, not refused; the adoption hook's values are refused as above. The
 * binding is one string in DeviceVxDs (and in NTMPDriver if the section
 * writes it; Rtenic's does not), with DevLoader *ndis. */
static int ndis51_kept_row(Inf *written, Line *l, int deleting, NetInstall *net)
{
    const char *root = value(written, field(l, 0));
    const char *subkey = value(written, field(l, 1));
    const char *name = value(written, field(l, 2));
    const char *flags = value(written, field(l, 3));
    const char *data = value(written, field(l, 4));
    if (!equal(root, "HKR") || *subkey)
        return ndis6_shadow(written, l, deleting);
    if (!(deleting && !*name) && !equal(name, "DevLoader") && !equal(name, "NTMPDriver") &&
        !equal(name, "DeviceVxDs"))
        return 0;
    if (deleting || (*flags && strtoul(flags, NULL, 0) != 0) || l->count != 5) {
        net->uncertain = 1;
        return 0;
    }
    if (equal(name, "DevLoader")) {
        net->uncertain |= !equal(data, "*ndis");
        net->ndis_loader = 1;
        return 0;
    }
    if (!*data || strchr(data, ',') || (net->leaf && !equal(net->leaf, data)))
        net->uncertain = 1;
    else if (net->collect)
        net->leaf = data;
    net->vxds |= equal(name, "DeviceVxDs");
    return 0;
}

/* Inspect the same install and local Needs sections that reach SETUPX.
 * Do not infer a copy or an effective registry value from a package-wide
 * module table: another model can install a different image at that leaf. */
static void ndis6_install(Inf *written, Section *install, NetInstall *net, unsigned depth)
{
    Line *l, *row;
    Section *list;
    const char *name, *dest, *source;
    size_t i, j;
    int copy, needs, include, addreg, delreg, rename, change_files, saw_copy = 0;
    if (!install || depth == PROBE_DEPTH) {
        net->uncertain = 1;
        return;
    }
    if (get(&net->visited, install->name) ||
        !put(&written->mem, &net->visited, install->name, install))
        return;
    for (l = install->first; l && split(written, l); l = l->next) {
        rename = equal(l->key, "RenFiles");
        change_files = rename || equal(l->key, "DelFiles");
        /* Keep the NDIS 6 rules for adoption. */
        net->ndis6_uncertain |= change_files;
        copy = equal(l->key, "CopyFiles");
        needs = equal(l->key, "Needs");
        include = equal(l->key, "Include");
        addreg = equal(l->key, "AddReg");
        delreg = equal(l->key, "DelReg");
        if (copy && saw_copy++)
            net->uncertain = 1;
        if (!copy && !needs && !include && !addreg && !delreg && !change_files)
            continue;
        for (i = 0; i < l->count; ++i) {
            name = copy ? copy_item(written, field(l, i)) : value(written, field(l, i));
            if (!*name || (addreg && net->loader && !strcmp(name, net->loader)))
                continue;
            if (include) {
                if (!equal(name, written->inf))
                    net->uncertain = 1;
                continue;
            }
            if (needs) {
                ndis6_install(written, section(written, name), net, depth + 1);
                continue;
            }
            if (copy && *name == '@') {
                if (!net->collect)
                    ndis6_copy(written, net, NULL, name + 1, name + 1);
                continue;
            }
            list = section(written, name);
            if (!list) {
                if (copy && equal(name, "DEFAULTDESTDIRS"))
                    net->ndis6_uncertain = 1;
                else
                    net->uncertain = 1;
                continue;
            }
            for (row = list->first; row && split(written, row); row = row->next) {
                if (copy) {
                    dest = value(written, field(row, 0));
                    source = value(written, field(row, 1));
                    if (!net->collect)
                        ndis6_copy(written, net, name, dest, *source ? source : dest);
                } else if (change_files) {
                    for (j = 0; j < (rename ? 2U : 1U) && j < row->count; ++j) {
                        dest = value(written, field(row, j));
                        if (equal(dest, net->leaf) || equal(dest, net->loader) || ends(dest, ".sys"))
                            net->uncertain = 1;
                    }
                } else if (net->kept ? ndis51_kept_row(written, row, delreg, net) :
                           ndis6_shadow(written, row, delreg)) {
                    net->shadowed = 1;
                }
            }
        }
    }
}

static int route_b_import(void *context, const char *module, const char *name,
                          unsigned ordinal, unsigned long iat)
{
    size_t length = strlen(module);
    (void)context;
    (void)ordinal;
    (void)iat;
    /* Route B's companion keys are module!symbol. The installed helper
     * also resolves the native providers on the target at adoption time. */
    if (length > 248)
        return 0;
    if (Wk6IsNdisModule(module)) {
        if (!name)
            return 0;
        if (route_b_name(hcN6Layer, name))
            return 1;
        if (!route_b_name(hcN6Forward, name))
            return 0;
    }
    if (name && equal(module, "ntoskrnl.exe") && route_b_name(hcN6Local, name))
        return 1;
    return !strchr(module, '!') && (!name || strlen(name) <= 254 - length);
}

static int route_b_leaf(const char *leaf)
{
    size_t i, n = strlen(leaf);
    if (equal(leaf, "WKN6R.SYS") || equal(leaf, "WKN51R.SYS"))
        return 0;
    if (n == 12 && (starts(leaf, "WK6R") || starts(leaf, "WK51")) &&
        leaf[4] >= '0' && leaf[4] <= '9' && leaf[5] >= '0' && leaf[5] <= '9' &&
        leaf[6] >= '0' && leaf[6] <= '9' && leaf[7] >= '0' && leaf[7] <= '9')
        return 0;
    for (i = 0; i < n; ++i) {
        unsigned c = lower((unsigned char)leaf[i]);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
            continue;
        if (c != '.' || !i || leaf[i - 1] == '.')
            return 0;
    }
    return n >= 5;
}

static void sha_hex(const unsigned char *data, size_t size, char sha[65]);

static int ndis6_intent(Inf *in, Inf *written, Section *s, const char *header,
                        char digest[65], int *ndis5)
{
    Run *r = in->run;
    NetInstall net;
    const char *why = NULL, *literal;
    int w95 = r->os == W95;
    digest[0] = 0;
    *ndis5 = 0;
    if (!in->net || r->x64 || (!w95 && r->os != W98SE && r->os != ME) ||
        !ends(s->w9_image, ".sys"))
        return 1;
    memset(&net, 0, sizeof(net));
    net.in = in;
    net.leaf = s->w9_image;
    net.loader = s->loader;
    ndis6_install(written, section(written, header), &net, 0);
    if (written->mem.failed)
        return 0;
    if (!net.image) {
        if (net.ambiguous)
            note(r, 1, "W25 the NDIS 5 miniport's buffer form cannot be told from its imports "
                 "(record 0129); it is installed through the system's NDIS as written: ", s->name);
        return 1;
    }
    literal = inf_literal(in, net.leaf);
    if (!literal)
        return 0;
    if (s->w9_ambiguous || net.uncertain || (!net.ndis5 && net.ndis6_uncertain) || net.copies != 1)
        why = "cannot resolve one service image and loader destination";
    else if (net.shadowed)
        why = net.ndis5 ? "existing INF entries conflict with the generated NDIS 5 adoption hook" :
                          "existing INF entries conflict with the generated NDIS 6 binding";
    else if (!safe_relative(net.leaf) ||
             strlen(literal) + strlen("HKR,,NTMPDriver,,") > INF_LINE_9X ||
             (w95 ? strlen(net.leaf) >= 64 : !route_b_leaf(net.leaf)))
        why = "installed SYS leaf is outside the loader or SETUPX limits";
    else if (net.kind != (net.ndis5 ? WK6_IMPORT_LEGACY : WK6_IMPORT_NDIS6) ||
             (!w95 && net.image->size > 16UL * 1024 * 1024))
        why = "image does not meet the route's PE import or size limits";
    if (why) {
        r->refusal = join(&r->mem, net.ndis5 ? "NDIS 5 " : "NDIS 6 ", why, ": ");
        if (r->refusal)
            r->refusal = join(&r->mem, r->refusal, s->name, "\r\n");
        return 0;
    }
    if (net.ndis5) {
        /* W25: WKN51R.SYS's adoption at the install (record 0148). */
        *ndis5 = 1;
        sha_hex(net.image->data, net.image->size, digest);
        return 1;
    }
    in->ndis6 = 1;
    if (!w95) {
        net.image->route_b = 1;
        sha_hex(net.image->data, net.image->size, digest);
    }
    return 1;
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

/* The header lines of TEXT (N bytes) that name NAME, as the parse reads a
 * header (spaces around taken off, without regard to case). */
static unsigned long headers_named(const char *text, size_t n, const char *name)
{
    const char *p = text, *end = text + n, *eol, *a, *b;
    size_t len = strlen(name);
    unsigned long count = 0;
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
            if ((size_t)(b - a) == len) {
                size_t i;
                for (i = 0; i < len && lower((unsigned char)a[i]) == lower((unsigned char)name[i]); ++i)
                    ;
                if (i == len)
                    ++count;
            }
        }
        p = eol;
        while (p < end && (*p == '\r' || *p == '\n'))
            ++p;
    }
    return count;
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
    return equal(l->key, "Needs") || equal(l->key, "RegisterDlls") ||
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
    Section *s, *t, *target, *page_files;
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
    page_files = section(in, "CopyFiles_NCPA32");
    for (t = e->first; t; t = t->next) {
        for (l = t->first; l; l = l->next) {
            if (!split(e, l))
                return 0;
            key = l->key;
            if (page_files && page_files->omitted_copy && starts(t->name, "SourceDisksFiles")) {
                name = value(e, key);
                if (listed(intel_page_dlls, COUNT(intel_page_dlls), name) &&
                    !get(&in->requested, name)) {
                    if (!edit_text(e, &edits, l->at, past_line(out, l->end), ""))
                        return 0;
                    continue;
                }
            }
            if (t->kind == DESTINATIONS && *key) {
                name = value(e, key);
                if (equal(name, "DefaultDestDir"))
                    continue;
                target = section(e, name);
                s = section(in, name);
                if (prune_empty && ((target && empty_list(target)) ||
                                    (!target && s && s->omitted_copy))) {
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

#define W25_HOOK "HKR,Ndi,NdiInstaller,,\"WKN6ADPT.DLL,WkN6AdoptNdi\""

/* W25 on a vendor 9x install section kept as written: the binding its own
 * AddReg closure writes (one leaf in DeviceVxDs and NTMPDriver), the one
 * copy of that leaf to directory 11, and, for an NT-form NDIS 5 miniport,
 * an added section on its AddReg line with the adoption hook and the
 * image's SHA-256, named under W19 and kept on the line by W20. A section
 * whose binding is not one leaf is left as written. */
static int w25_kept(Inf *in, Buffer *out, Map *added)
{
    Run *r = in->run;
    Inf e;
    Edit *edits = NULL;
    Buffer tail = {0};
    Section *s, *t;
    NetInstall net;
    Line *l;
    const char *header, *name, *why, *leaf, *text, *entry, **fields;
    char digest[65];
    size_t i;
    int ok = 0, reserved = 0;
    if (!parse_written(in, &e, out->s, out->n))
        goto done;
    for (s = in->first; s; s = s->next) {
        if (!s->install_role || !s->used || !s->output || s->loader || s->kind != OTHER)
            continue;
        header = header_name(in, s->output);
        t = header ? section(&e, header) : NULL;
        if (!t)
            continue;
        memset(&net, 0, sizeof(net));
        net.in = in;
        net.kept = net.collect = 1;
        ndis6_install(&e, t, &net, 0);
        if (e.mem.failed)
            goto done;
        if (!net.leaf || net.uncertain || !net.ndis_loader || !net.vxds)
            continue;
        leaf = net.leaf;
        memset(&net, 0, sizeof(net));
        net.in = in;
        net.kept = 1;
        net.leaf = leaf;
        ndis6_install(&e, t, &net, 0);
        if (e.mem.failed)
            goto done;
        if (!net.ndis5) {
            if (net.ambiguous)
                note(r, 1, "W25 the NDIS 5 miniport's buffer form cannot be told from its imports "
                     "(record 0129); it is installed through the system's NDIS as written: ", s->name);
            continue;
        }
        why = NULL;
        if (net.uncertain || net.copies != 1)
            why = "cannot resolve one miniport image and loader destination";
        else if (net.shadowed)
            why = "existing INF entries conflict with the generated NDIS 5 adoption hook";
        else if (!safe_relative(leaf) || !route_b_leaf(leaf))
            why = "installed SYS leaf is outside the loader or SETUPX limits";
        else if (net.kind != WK6_IMPORT_LEGACY || net.image->size > 16UL * 1024 * 1024)
            why = "image does not meet the route's PE import or size limits";
        if (why) {
            r->refusal = join(&r->mem, "NDIS 5 ", why, ": ");
            if (r->refusal)
                r->refusal = join(&r->mem, r->refusal, s->name, "\r\n");
            goto done;
        }
        if (!reserved) {
            if (!reserve_written(in, &e, &reserved))
                goto done;
        }
        sha_hex(net.image->data, net.image->size, digest);
        name = added_name(in, s->output, ".INFCONV.W25");
        if (!name || !add_name(in, added, name, 1, header, "AddReg"))
            goto done;
        in->current = NULL;
        l = lookup(&e, t, "AddReg");
        if (l) {
            fields = allocate(&e.mem, (l->count + 1) * sizeof(*fields));
            if (!fields)
                goto done;
            for (i = 0; i < l->count; ++i)
                fields[i] = l->fields[i];
            fields[i] = name;
            text = with_fields(&e, l->key, fields, l->count + 1);
            if (!text || !edit_text(&e, &edits, l->at, l->end, text))
                goto done;
            change(in, "W25", s, l->raw, text, "adoption hook for an NT-form NDIS 5 miniport");
        } else {
            text = join(&e.mem, "AddReg = ", name, "\r\n");
            if (!text || !edit_text(&e, &edits, past_line(out, t->header_end),
                                    past_line(out, t->header_end), text))
                goto done;
            change(in, "W25", s, NULL, join(&in->mem, "AddReg = ", "", name),
                   "adoption hook for an NT-form NDIS 5 miniport");
        }
        add(&tail, "\r\n[");
        add(&tail, name);
        line(&tail, "]");
        line(&tail, W25_HOOK);
        change(in, "W25", s, NULL, W25_HOOK, "NDIS 5 NetDi installer: adoption through WKN51R.SYS");
        entry = join(&in->mem, "HKR,Ndi,WkN51Adopt,,\"", digest, "\"");
        if (!entry)
            goto done;
        line(&tail, entry);
        change(in, "W25", s, NULL, entry, "selected miniport SHA-256");
    }
    ok = (!edits && !tail.n) || apply_edits(out, edits, &tail);
done:
    if (!ok && !r->refusal)
        in->mem.failed = 1;
    free_arena(&e.mem);
    free(tail.s);
    return ok;
}

/* W9, W19 and W20 on 9x, on OUT, the converted INF (above). */
static int settle_9x(Inf *in, Buffer *out)
{
    Run *r = in->run;
    Inf e;
    Buffer text = {0}, tail = {0};
    Map added = {0}, renamed = {0};
    Section *s, *t;
    Line *l;
    Edit *edits = NULL;
    const char **names = NULL, *ndi, *header, *install;
    unsigned long *uses = NULL;
    char digest[65];
    struct Later *k;
    size_t i;
    int ok = 0, reserved = 0, ndis5;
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
            ndi = names[i] && in->net && r->os != W95 && s->ethernet ?
                  added_name(in, s->output, ".INFCONV.Ndi") : NULL;
            if (!names[i] || (in->net && r->os != W95 && s->ethernet && !ndi) ||
                !add_name(in, &added, names[i], 0, install, "AddReg") ||
                (ndi && !add_name(in, &added, ndi, 3, names[i], "")) ||
                !ndis6_intent(in, &e, s, install, digest, &ndis5) ||
                !w9_loader(in, s, names[i], ndi, *digest ? digest : NULL, ndis5, &tail))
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
    /* W25 on 98 SE and Me: a kept vendor 9x install section whose miniport
     * is an NT-form NDIS 5 image gets the adoption hook (record 0148). */
    if (in->net && !r->x64 && (r->os == W98SE || r->os == ME) && !w25_kept(in, out, &added))
        goto done;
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
            if (in->ndis6 && (strlen(t->name) > SECTION_NAME_9X ||
                              strlen(l->raw) > INF_LINE_9X)) {
                r->refusal = "NDIS 6 converted INF exceeds the SETUPX line or section name limit."
                             SETUPX_DEVICE_ADVICE;
                goto done;
            }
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
    if (e.mem.failed)
        goto done;
    for (i = 0; i < added.cap; ++i) {
        Added *a = added.items[i].key ? added.items[i].value : NULL;
        if (a && (a->stray || a->seen != a->refs || !section(&e, a->name) ||
                  headers_named(out->s, out->n, a->name) != 1)) {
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

typedef struct {
    Section *service, *event;
    Line *binary, *type, *start, *reg, *event_reg;
    const char *old_service, *old_image, *source_image, *name, *leaf;
    const char *loader;
    Map vendor_lists;
    int different_events, event_rows, owned_event;
} Wkn6Binding;

static const char *resolved(Inf *in, const Line *l, size_t i)
{
    return value(in, field(l, i));
}

static int wkn6_edit(Inf *in, Section *s, Line *l, const char *text)
{
    if (!text)
        return 0;
    in->current = l;
    change(in, "WKN6", s, l->raw, text, "loader binding");
    l->raw = text;
    l->fields = NULL;
    return split(in, l);
}

static int wkn6_append(Inf *in, Section *s, const char *text)
{
    Line *l = allocate(&in->mem, sizeof(*l));
    if (!l || !text)
        return 0;
    memset(l, 0, sizeof(*l));
    l->raw = text;
    *s->last = l;
    s->last = &l->next;
    return 1;
}

/* Keep one copy only when each definition matches the first, including
 * line order and count. Multiple rows within one definition stay intact. */
static int wkn6_fold_section(Inf *in, Section *s)
{
    SectionBoundary *first = s->boundary, *b;
    Line **end = s->last, **a, **c;
    size_t i;
    if (!first || s->kind == MODELS || s->kind == MANUFACTURER || s->kind == STRINGS)
        return 1;
    while (first->previous)
        first = first->previous;
    for (b = s->boundary; b; b = b->previous) {
        a = &s->first;
        c = b->start;
        while (a != first->start && c != end) {
            if (!split(in, *a) || !split(in, *c))
                return 0;
            if (!equal((*a)->key, (*c)->key) || (*a)->count != (*c)->count ||
                (!*(*a)->key && ((*a)->raw[0] == '=') != ((*c)->raw[0] == '=')))
                return 1;
            for (i = 0; i < (*a)->count; ++i)
                if (strcmp(field(*a, i), field(*c, i)))
                    return 1;
            a = &(*a)->next;
            c = &(*c)->next;
        }
        if (a != first->start || c != end)
            return 1;
        end = b->start;
    }
    s->last = first->start;
    *s->last = NULL;
    s->repeated = 0;
    /* A lookup before binding may have indexed a discarded line. */
    memset(&s->keys, 0, sizeof(s->keys));
    return 1;
}

/* Use the same case-insensitive, token-resolved keys Setup uses, while
 * rejecting duplicate rows whose effective value might differ. */
static int wkn6_row(Inf *in, Section *s, const char *key, Line **row)
{
    Line *l;
    *row = NULL;
    for (l = s ? s->first : NULL; l; l = l->next) {
        if (!split(in, l))
            return 0;
        if (equal(value(in, l->key), key)) {
            if (*row || s->repeated)
                return wkn6_refuse(in, "WKN6 ambiguous key: ", key);
            *row = l;
        }
    }
    return 1;
}

static int wkn6_number(const char *text, unsigned long *n)
{
    unsigned long base = 10, number = 0, digit;
    const char *hex = starts(text, "0x");
    if (hex) {
        base = 16;
        text = hex;
    }
    if (!*text)
        return 0;
    for (; *text; ++text) {
        if (*text >= '0' && *text <= '9')
            digit = (unsigned long)(*text - '0');
        else if (*text >= 'a' && *text <= 'f')
            digit = (unsigned long)(*text - 'a' + 10);
        else if (*text >= 'A' && *text <= 'F')
            digit = (unsigned long)(*text - 'A' + 10);
        else
            return 0;
        if (digit >= base || number > (0xffffffffUL - digit) / base)
            return 0;
        number = number * base + digit;
    }
    *n = number;
    return 1;
}

/* The associated-service bit and service-install field are the NT
 * AddService form used by the reference INFs in record 0089, section 3. */
static int wkn6_service(Inf *in, Wkn6Binding *b, Section *root)
{
    Section *s = decorated(in, root->name, ".Services"), *install, *found = NULL;
    Section *event = NULL;
    Line *l, *group;
    const char *service = NULL, *binary, *leaf;
    unsigned long flags, type, start;
    if (!s || s->repeated)
        return wkn6_refuse(in, "WKN6 missing or repeated .Services section: ", root->name);
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 0;
        if (!equal(l->key, "AddService"))
            continue;
        flags = 0;
        if (*resolved(in, l, 1) && !wkn6_number(resolved(in, l, 1), &flags))
            return wkn6_refuse(in, "WKN6 invalid AddService flags: ", l->raw);
        if (!(flags & 2))
            continue;
        service = resolved(in, l, 0);
        install = section(in, resolved(in, l, 2));
        if (found || !install || install->repeated || !*service ||
            !safe_relative(service) || basename_of(service) != service ||
            strchr(service, '%') || strchr(service, ',') ||
            equal(service, "WKN6") || wkn6_reserved(service) ||
            (b->service && (install != b->service || !equal(b->old_service, service))))
            return wkn6_refuse(in, "WKN6 ambiguous or unsupported associated service: ", l->raw);
        found = install;
        /* XP DDK, INF AddService Directive: the log defaults to System
         * and the source to the service name. Uninstall only checks that source. */
        if ((!*resolved(in, l, 4) || equal(resolved(in, l, 4), "System")) &&
            !*resolved(in, l, 5))
            event = section(in, resolved(in, l, 3));
    }
    if (!found)
        return wkn6_refuse(in, "WKN6 no associated service: ", s->name);
    if (b->service) {
        if (b->event != event)
            b->different_events = 1;
        return 1;
    }
    b->service = found;
    b->event = event;
    b->old_service = service;
    if (!wkn6_row(in, found, "ServiceBinary", &b->binary) ||
        !wkn6_row(in, found, "ServiceType", &b->type) ||
        !wkn6_row(in, found, "StartType", &b->start) ||
        !wkn6_row(in, found, "LoadOrderGroup", &group) ||
        !wkn6_row(in, found, "AddReg", &b->reg))
        return 0;
    binary = b->binary ? resolved(in, b->binary, 0) : "";
    leaf = starts(binary, "%12%");
    if (!b->binary || b->binary->count != 1 || !leaf || !separator(*leaf) ||
        !*++leaf || basename_of(leaf) != leaf || !safe_relative(leaf) ||
        strchr(leaf, '%') || !ends(leaf, ".sys") || wkn6_reserved(leaf) ||
        !b->type || b->type->count != 1 || !wkn6_number(resolved(in, b->type, 0), &type) ||
        type != 1 || !b->start || b->start->count != 1 ||
        !wkn6_number(resolved(in, b->start, 0), &start) || start > 4 ||
        !group || group->count != 1 || !*resolved(in, group, 0))
        return wkn6_refuse(in, "WKN6 needs a kernel service with a drivers-directory image and load-order group: ",
                          found->name);
    b->old_image = b->source_image = leaf;
    return 1;
}

static int wkn6_read_loader(Inf *in)
{
    Run *r = in->run;
    const unsigned char *data;
    size_t size;
    Pe pe;
    int rc;
    if (!r->running)
        return wkn6_refuse(in, "WKN6 converts on the system the adapter is for: "
                          "run the converter on that system after installing NDIS 6.20 (Windows 7) "
                          "from DESKTOP\\WPA\\SETUP.EXE: ", in->inf);
    if (r->wkn6_loader)
        return 1;
    rc = r->io->driver ? r->io->driver(r->io->context, WKN6_BINARY, &data, &size) : 0;
    if (rc == 0)
        return wkn6_refuse(in, "WKN6 needs this system's WKN6.SYS: install NDIS 6.20 (Windows 7) "
                          "from DESKTOP\\WPA\\SETUP.EXE first, then convert: ", in->inf);
    if (rc != 1)
        return wkn6_refuse(in, "WKN6 cannot read this system's WKN6.SYS: ", in->inf);
    if (!pe_open(&pe, data, size) || !pe.x64 != !r->x64 ||
        pe.machine != (r->x64 ? 0x8664U : 0x14cU)) {
        r->io->release(r->io->context, data);
        return wkn6_refuse(in, r->x64 ? "WKN6 this system's WKN6.SYS is not an x64 loader: " :
                                       "WKN6 this system's WKN6.SYS is not an x86 loader: ", in->inf);
    }
    r->wkn6_loader = data;
    r->wkn6_loader_size = size;
    sha_hex(data, size, r->wkn6_loader_sha);
    return 1;
}

/* Windows loads one image file per service. Give each package a loader
 * copy beside its renamed vendor image (record 0117, question 916). */
static int wkn6_loader_media(Inf *in, Wkn6Binding *b, const char *diskpath, const char *subdir)
{
    static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUV";
    Run *r = in->run;
    unsigned char digest[32];
    unsigned long bits;
    char leaf[] = "W6000000.SYS";
    const char *output, *path;
    File *file;
    size_t i;
    int rc;
    WkSha256(b->name, strlen(b->name), digest);
    bits = (unsigned long)digest[0] << 22 | (unsigned long)digest[1] << 14 |
           (unsigned long)digest[2] << 6 | (unsigned long)digest[3] >> 2;
    for (i = 8; i > 2; bits >>= 5)
        leaf[--i] = digits[bits & 31];
    if (r->io->image_user) {
        rc = r->io->driver(r->io->context, leaf, NULL, NULL);
        if (rc < 0)
            return wkn6_refuse(in, "WKN6 cannot check this system's loader copy: ", leaf);
        if (rc == 1) {
            rc = r->io->image_user(r->io->context, leaf, b->name);
            if (rc < 0)
                return wkn6_refuse(in, "WKN6 cannot read this system's services: ", leaf);
            if (rc == 1)
                return wkn6_refuse(in, "WKN6 loader copy name is already used by another service on this system: ",
                                  leaf);
        }
    }
    b->loader = slice(&in->mem, leaf, sizeof(leaf) - 1);
    output = media_path(in, diskpath, subdir, leaf);
    path = output ? join(&in->mem, r->input, "/", output) : NULL;
    if (!b->loader || !path || section(in, leaf) || r->io->exists(r->io->context, path) != 0 ||
        get(&r->files, output) || get(&r->modules, leaf) ||
        !(file = add_file(r, output, r->wkn6_loader, r->wkn6_loader_size, 1)))
        return wkn6_refuse(in, "WKN6 loader copy name collision: ", leaf);
    logv(r, "file", WKN6_BINARY, " -> ", output, " (WKN6 loader copy)", (char *)NULL);
    return put(&in->mem, &in->requested, b->loader, file);
}

static int wkn6_media(Inf *in, Wkn6Binding *b, const char *inf_sha)
{
    Run *r = in->run;
    Line *file = NULL, *disk = NULL, *row;
    size_t i, size;
    const char *id, *diskpath, *subdir, *input, *output, *path, *tagpath;
    const unsigned char *data;
    char sha[65], service[sizeof(WKN6_PREFIX) + 49];
    File *media;
    Pe pe;
    unsigned long flags;
    int cabinet;
    /* P2 gives each decorated row precedence. Check both sections for
     * duplicate keys before using the effective media mapping. */
    for (i = 0; i < 2; ++i) {
        if (!wkn6_row(in, in->sources[i], b->source_image, &row))
            return 0;
        if (!file)
            file = row;
    }
    if (!file)
        return wkn6_refuse(in, "WKN6 no SourceDisksFiles entry: ", b->source_image);
    id = resolved(in, file, 0);
    for (i = 0; i < 2; ++i) {
        if (!wkn6_row(in, in->names[i], id, &row))
            return 0;
        if (!disk)
            disk = row;
    }
    if (!disk || !*id)
        return wkn6_refuse(in, "WKN6 no source disk: ", id);
    /* XP DDK, INF SourceDisksNames Section: 0x10 forces cabinet media
     * even with a loose file present. Server 2003 (5.2) follows the same rule. */
    if ((r->os == XP || r->os == WS03) &&
        wkn6_number(resolved(in, disk, 4), &flags) && flags == 0x10)
        return wkn6_refuse(in, "WKN6 needs a loose vendor image: ", b->source_image);
    diskpath = resolved(in, disk, 3);
    subdir = resolved(in, file, 1);
    input = media_path(in, diskpath, subdir, b->source_image);
    in->wkn6_probe = 1;
    cabinet = tag_cabinet(in, disk, diskpath, &tagpath);
    in->wkn6_probe = 0;
    if (!input || get(&r->files, input) || cabinet != 0 ||
        read_inside(r, &in->mem, input, &data, &size) != 1)
        return wkn6_refuse(in, "WKN6 needs a loose vendor image: ", b->source_image);
    r->ndis6_import = 0;
    if (!pe_open(&pe, data, size) || !pe.x64 != !r->x64 ||
        pe.machine != (r->x64 ? 0x8664U : 0x14cU) ||
        !pe_imports(r, &pe, NULL) || !r->ndis6_import) {
        r->io->release(r->io->context, data);
        return wkn6_refuse(in, r->x64 ?
                          "WKN6 needs PE32+ x64 with ndis.sys!NdisMRegisterMiniportDriver: " :
                          "WKN6 needs PE32 x86 with ndis.sys!NdisMRegisterMiniportDriver: ",
                          b->source_image);
    }
    if (!wkn6_read_loader(in)) {
        r->io->release(r->io->context, data);
        return 0;
    }
    /* The image and INF hashes keep the name stable for the same package
     * and separate it from other images and INFs. */
    sha_hex(data, size, sha);
    sprintf(service, WKN6_PREFIX "%.32s_%.16s", sha, inf_sha);
    b->name = slice(&in->mem, service, strlen(service));
    b->leaf = join(&in->mem, service, "", ".sys");
    output = b->leaf ? media_path(in, diskpath, subdir, b->leaf) : NULL;
    path = output ? join(&in->mem, r->input, "/", output) : NULL;
    if (!path || !b->name || section(in, b->name) || section(in, b->leaf) ||
        r->io->exists(r->io->context, path) != 0 ||
        get(&r->files, output) || get(&r->modules, b->leaf) ||
        !(media = add_file(r, output, data, size, 1))) {
        r->io->release(r->io->context, data);
        return wkn6_refuse(in, "WKN6 vendor image name collision: ", b->leaf ? b->leaf : b->source_image);
    }
    logv(r, "file", input, " -> ", output, " (WKN6 vendor image)", (char *)NULL);
    return put(&in->mem, &in->requested, b->leaf, media) &&
           put(&r->mem, &r->renamed, slice(&r->mem, input, strlen(input)), r) &&
           wkn6_loader_media(in, b, diskpath, subdir);
}

static int wkn6_external_needs(Inf *in, Section *s, const char *need)
{
    const char *file = external_need_inf(need);
    Line *l;
    size_t i;
    /* Use the existing system-INF rules where the association is known.
     * Other external pairs retain the ordinary W7 warning. With no
     * remaining Include, a missing Needs can only be an unresolved local
     * section. */
    if (file)
        return includes(in, s, file);
    if (starts(need, "VWiFiBus.") && includes(in, s, "netvwifibus.inf"))
        return 0;
    for (l = s->first; l; l = l->next) {
        if (!split(in, l))
            return 0;
        if (equal(l->key, "Include"))
            for (i = 0; i < l->count; ++i) {
                const char *name = resolved(in, l, i);
                if (*name && !equal(name, in->inf) && !equal(name, "netvwifibus.inf"))
                    return 1;
            }
    }
    return 0;
}

static int wkn6_follow(Inf *in, const char *name, int kind)
{
    Section *target = section(in, name);
    if (!target || target->model_declared || !matching_section(in, name) ||
        (target->kind != OTHER && target->kind != kind) ||
        (kind != OTHER && target->wkn6_directives))
        return wkn6_refuse(in, "WKN6 missing or incompatible section: ", name);
    if (kind == OTHER)
        target->wkn6_directives = 1;
    enqueue(in, target, kind);
    return 1;
}

/* Discover the selected install closure before editing any references.
 * A section's kind determines how its positional fields are interpreted. */
static int wkn6_closure(Inf *in)
{
    Section *s;
    Line *l;
    size_t i;
    const char *name;
    for (s = in->queue; s; s = s->queued) {
        if (s->kind != MODELS && s->kind != MANUFACTURER && s->kind != STRINGS && s->repeated)
            return wkn6_refuse(in, "WKN6 repeated section in install closure: ", s->name);
        if (s->kind != OTHER)
            continue;
        for (l = s->first; l; l = l->next) {
            if (!split(in, l))
                return 0;
            if (equal(l->key, "RenFiles") || equal(l->key, "DelFiles") ||
                equal(l->key, "DelService") ||
                equal(l->key, "CopyINF") || equal(l->key, "UmdfService"))
                return wkn6_refuse(in, "WKN6 unsupported install directive: ", l->raw);
            if (equal(l->key, "Needs") || equal(l->key, "CopyFiles") ||
                equal(l->key, "AddReg") || equal(l->key, "DelReg")) {
                for (i = 0; i < l->count; ++i) {
                    name = equal(l->key, "CopyFiles") ? copy_item(in, field(l, i)) :
                           resolved(in, l, i);
                    if (!*name)
                        continue;
                    if (equal(l->key, "Needs") && !section(in, name) &&
                        wkn6_external_needs(in, s, name))
                        continue;
                    if (equal(l->key, "CopyFiles") && *name == '@')
                        continue;
                    if (!wkn6_follow(in, name, equal(l->key, "CopyFiles") ? COPYLIST :
                                    equal(l->key, "AddReg") ? ADDREG :
                                    equal(l->key, "DelReg") ? DELREG : OTHER))
                        return 0;
                }
            } else if (equal(l->key, "AddService")) {
                if (!wkn6_follow(in, resolved(in, l, 2), OTHER) ||
                    (*resolved(in, l, 3) && !wkn6_follow(in, resolved(in, l, 3), OTHER)))
                    return 0;
            } else if (equal(l->key, "KmdfService") && !wkn6_keeps_kmdf(in->run)) {
                continue;
            } else if (equal(l->key, "KmdfService")) {
                const char *wdf = resolved(in, l, 1);
                Line *version;
                if (!wkn6_follow(in, wdf, OTHER) ||
                    !wkn6_row(in, section(in, wdf), "KmdfLibraryVersion", &version))
                    return 0;
                if (!version || version->count != 1 || !*resolved(in, version, 0))
                    return wkn6_refuse(in, "WKN6 missing KMDF library version: ", wdf);
            } else if (equal(l->key, "Include")) {
                for (i = 0; i < l->count; ++i) {
                    const char *path;
                    name = resolved(in, l, i);
                    if (!*name || equal(name, in->inf))
                        continue;
                    path = safe_relative(name) && basename_of(name) == name ?
                           join(&in->mem, in->run->input, "/", name) : NULL;
                    if (!path || in->run->io->exists(in->run->io->context, path) != 0)
                        return wkn6_refuse(in, "WKN6 unsupported package-local Include: ", name);
                }
            } else if (!drop_rule(in, s, l)) {
                follow(in, s, l);
            }
        }
    }
    return 1;
}

static int wkn6_copy_dir(Inf *in, const char *key)
{
    Section *dirs = section(in, "DestinationDirs");
    Line *l;
    unsigned long dir;
    return wkn6_row(in, dirs, key, &l) &&
           (l || wkn6_row(in, dirs, "DefaultDestDir", &l)) &&
           l && wkn6_number(resolved(in, l, 0), &dir) && dir == 12 &&
           !*resolved(in, l, 1);
}

static int wkn6_copy_list(Inf *in, Wkn6Binding *b, Section *s)
{
    Line *l;
    Line *vendor = NULL;
    unsigned long flags;
    for (l = s->first; l; l = l->next) {
        const char *dest, *src;
        if (!split(in, l))
            return 0;
        dest = resolved(in, l, 0);
        src = resolved(in, l, 1);
        if (*l->key || !*dest || !safe_relative(dest) || basename_of(dest) != dest ||
            (*src && (!safe_relative(src) || basename_of(src) != src)) ||
            wkn6_reserved(dest) || wkn6_reserved(src))
            return wkn6_refuse(in, "WKN6 unsupported or reserved CopyFiles entry: ", l->raw);
        if (!equal(dest, b->old_image)) {
            if (equal(src, b->old_image))
                return wkn6_refuse(in, "WKN6 unexpected destination for vendor image: ", l->raw);
            continue;
        }
        if (vendor || *resolved(in, l, 2) || l->count > 5 ||
            (*field(l, 1) && !*src) ||
            (l->count == 5 && (*resolved(in, l, 3) ||
                               !wkn6_number(resolved(in, l, 4), &flags))) ||
            (l->count == 4 && *field(l, 3) && !wkn6_number(resolved(in, l, 3), &flags)) ||
            !wkn6_copy_dir(in, s->name))
            return wkn6_refuse(in, "WKN6 ambiguous or unsupported vendor copy row: ", l->raw);
        if (!*src)
            src = dest;
        if (!ends(src, ".sys") || strchr(src, '%') ||
            (b->vendor_lists.count && !equal(src, b->source_image)))
            return wkn6_refuse(in, "WKN6 conflicting vendor copy source: ", l->raw);
        b->source_image = src;
        vendor = l;
    }
    return !vendor || put(&in->mem, &b->vendor_lists, s->name, vendor);
}

static int wkn6_rename_copy(Inf *in, Wkn6Binding *b, Section *s, Line *l)
{
    const char *fields[4];
    fields[0] = b->leaf;
    fields[1] = *field(l, 1) ? b->leaf : "";
    fields[2] = field(l, 2);
    /* Some vendor rename rows leave an extra empty field before the flags.
     * XP's copy row places the flags in field four. */
    fields[3] = field(l, l->count == 5 ? 4 : 3);
    return wkn6_edit(in, s, l, with_fields(in, "", fields, l->count == 5 ? 4 : l->count)) &&
           wkn6_append(in, s, b->loader);
}

static int wkn6_copy_directive(Inf *in, Wkn6Binding *b, Section *s, Line *l, size_t *copies)
{
    const char *name, *file, **fields;
    size_t i;
    int changed = 0;
    fields = allocate(&in->mem, (l->count + 1) * sizeof(*fields));
    if (!fields)
        return 0;
    for (i = 0; i < l->count; ++i) {
        fields[i] = field(l, i);
        name = copy_item(in, fields[i]);
        if (*name != '@') {
            if (get(&b->vendor_lists, name))
                ++*copies;
            continue;
        }
        file = name + 1;
        if (!*file || !safe_relative(file) || basename_of(file) != file || wkn6_reserved(file))
            return wkn6_refuse(in, "WKN6 unsupported or reserved direct copy: ", name);
        if (!equal(file, b->old_image)) {
            if (equal(file, b->source_image))
                return wkn6_refuse(in, "WKN6 vendor source has another copy destination: ", name);
            continue;
        }
        if (!s->install_role || !equal(b->source_image, b->old_image) ||
            !wkn6_copy_dir(in, "DefaultDestDir"))
            return wkn6_refuse(in, "WKN6 direct vendor copy must install in directory 12: ", s->name);
        fields[i] = join(&in->mem, "@", "", b->leaf);
        if (!fields[i])
            return 0;
        ++*copies;
        changed = 1;
    }
    if (!changed)
        return 1;
    fields[l->count] = join(&in->mem, "@", "", b->loader);
    return fields[l->count] &&
           wkn6_edit(in, s, l, with_fields(in, l->key, fields, l->count + 1));
}

static int wkn6_service_setting(const char *entry)
{
    return equal(entry, "ImagePath") || equal(entry, "Start") ||
           equal(entry, "Type") || equal(entry, "Group");
}

/* XP reads EventMessageFile as a semicolon-separated list of modules. */
static int wkn6_event_message(Inf *in, Wkn6Binding *b, Section *s, Line *l, const char *data)
{
    static const char drivers[] = "%SystemRoot%\\System32\\drivers\\";
    static const char messages[] = "%SystemRoot%\\System32\\netevent.dll;";
    const char *part, *leaf, *end, *text;
    Buffer out = {0};
    int changed = 0;
    size_t i;
    Line *reg = b->event_reg;
    unsigned long flags;
    int event = 0;
    for (i = 0; reg && i < reg->count; ++i)
        if (equal(resolved(in, reg, i), s->name))
            event = 1;
    if (event)
        ++b->event_rows;
    if (l->count != 5 || !wkn6_number(resolved(in, l, 3), &flags) || flags != 0x20000)
        return 1;
    for (part = data; *part; part = *end ? end + 1 : end) {
        for (end = part; *end && *end != ';' && *end != ','; ++end)
            ;
        leaf = starts(part, drivers);
        if (leaf && leaf < end &&
            (starts(leaf, b->old_image) == end || starts(leaf, b->source_image) == end)) {
            append(&out, part, (size_t)(leaf - part));
            add(&out, b->leaf);
            changed = 1;
        } else {
            append(&out, part, (size_t)(end - part));
        }
        if (*end)
            add(&out, ";");
    }
    text = changed && !out.failed ? inf_literal(in, out.s) : NULL;
    if (event && text) {
        part = starts(out.s, messages);
        leaf = starts(part ? part : out.s, drivers);
        if (leaf && equal(leaf, b->leaf))
            b->owned_event = part ? 2 : 1;
    }
    free(out.s);
    return !changed || (text && wkn6_edit(in, s, l, field_replace(in, l, 4, text)));
}

/* An AddReg data field can contain a list of module paths. */
static int wkn6_image_reference(const Wkn6Binding *b, const char *data)
{
    const char *end, *leaf, *p;
    while (*data) {
        while (whitespace(*data))
            ++data;
        leaf = data;
        for (end = data; *end && *end != ',' && *end != ';'; ++end)
            if (separator(*end))
                leaf = end + 1;
        p = end;
        while (p > leaf && whitespace(p[-1]))
            --p;
        if (starts(leaf, b->old_image) == p || starts(leaf, b->source_image) == p)
            return 1;
        data = *end ? end + 1 : end;
    }
    return 0;
}

static int wkn6_registry(Inf *in, Wkn6Binding *b, Section *s, Line *l)
{
    const char *root = resolved(in, l, 0), *key = resolved(in, l, 1);
    const char *entry = resolved(in, l, 2), *data = resolved(in, l, 4);
    const char *services = starts(key, "SYSTEM\\CurrentControlSet\\Services\\");
    const char *tail, *replacement;
    size_t i;
    const char **fields;
    int changed = 0;
    if (b->reg && equal(root, "HKR") && !*key && wkn6_service_setting(entry))
        for (i = 0; i < b->reg->count; ++i)
            if (equal(resolved(in, b->reg, i), s->name))
                return wkn6_refuse(in, "WKN6 registry override of service configuration: ", l->raw);
    if (equal(entry, "WkNdis6Image") || equal(entry, "WkNdis6Conversion") ||
        equal(entry, "WkNdis6Event") || equal(entry, "WkNdis6Loader") ||
        equal(entry, "WkNdis6LoaderSha256"))
        return wkn6_refuse(in, "WKN6 existing loader parameter: ", l->raw);
    if (equal(root, "HKR") && equal(key, "Ndi") && equal(entry, "Service")) {
        unsigned long flags = 0;
        const char *f = resolved(in, l, 3);
        if (l->count != 5 || !equal(data, b->old_service) ||
            (*f && (!wkn6_number(f, &flags) || flags != 0)))
            return wkn6_refuse(in, "WKN6 conflicting Ndi service: ", l->raw);
        replacement = join(&in->mem, "\"", b->name, "\"");
        return replacement && wkn6_edit(in, s, l, field_replace(in, l, 4, replacement));
    }
    if (equal(root, "HKR") && equal(key, "Ndi") && equal(entry, "CoServices")) {
        fields = allocate(&in->mem, l->count * sizeof(*fields));
        if (!fields)
            return 0;
        for (i = 0; i < l->count; ++i) {
            fields[i] = field(l, i);
            if (i >= 4 && equal(resolved(in, l, i), b->old_service)) {
                fields[i] = inf_literal(in, b->name);
                if (!fields[i])
                    return 0;
                changed = 1;
            }
        }
        return !changed || wkn6_edit(in, s, l, with_fields(in, "", fields, l->count));
    }
    if (equal(root, "HKLM") && services) {
        if (starts(services, WKN6_PREFIX) || within("WKN6", services))
            return wkn6_refuse(in, "WKN6 reserved registry service: ", l->raw);
        tail = starts(services, b->old_service);
        if (tail && (!*tail || *tail == '\\')) {
            if (!*tail && wkn6_service_setting(entry))
                return wkn6_refuse(in, "WKN6 registry override of service configuration: ", l->raw);
            replacement = join(&in->mem, "SYSTEM\\CurrentControlSet\\Services\\", b->name, tail);
            if (replacement)
                replacement = inf_literal(in, replacement);
            if (!replacement || !wkn6_edit(in, s, l, field_replace(in, l, 1, replacement)))
                return 0;
        }
    }
    if (equal(root, "HKR") && !*key && equal(entry, "EventMessageFile")) {
        if (!wkn6_event_message(in, b, s, l, data))
            return 0;
        data = resolved(in, l, 4);
    }
    for (i = 4; i < l->count; ++i)
        if (wkn6_image_reference(b, i == 4 ? data : resolved(in, l, i)))
            return wkn6_refuse(in, "WKN6 unsupported registry reference to vendor image: ", l->raw);
    return 1;
}

static int wkn6_service_reference(Inf *in, Wkn6Binding *b, Section *s, Line *l)
{
    const char *name = resolved(in, l, 0);
    int service = equal(l->key, "AddService");
    unsigned long flags = 0;
    Section *install, *other;
    Line *binary;
    if (!service) {
        if (!equal(name, b->old_service))
            return wkn6_refuse(in, "WKN6 conflicting KMDF service: ", l->raw);
    } else {
        install = section(in, resolved(in, l, 2));
        if (!*name || wkn6_reserved(name) || equal(name, "WKN6") ||
            (*resolved(in, l, 1) && !wkn6_number(resolved(in, l, 1), &flags)))
            return wkn6_refuse(in, "WKN6 invalid or reserved service reference: ", l->raw);
        if (!(flags & 2)) {
            binary = lookup(in, install, "ServiceBinary");
            if (install == b->service || equal(name, b->old_service) ||
                (binary && (wkn6_image_reference(b, resolved(in, binary, 0)) ||
                            wkn6_reserved(basename_of(resolved(in, binary, 0))))))
                return wkn6_refuse(in, "WKN6 auxiliary service collides with loader binding: ", l->raw);
            return 1;
        }
        other = ends(s->name, ".Services") ?
                section(in, slice(&in->mem, s->name, strlen(s->name) - strlen(".Services"))) : NULL;
        if (!other || !other->install_role || install != b->service || !equal(name, b->old_service))
            return wkn6_refuse(in, "WKN6 conflicting associated service: ", l->raw);
    }
    return wkn6_edit(in, s, l, field_replace(in, l, 0, b->name));
}

static int wkn6_references(Inf *in, Wkn6Binding *b)
{
    Section *s;
    Line *l, *vendor;
    size_t copies;
    /* Rewrite references in every reached section, but claim the Event
     * Log source only when its AddReg directive is unambiguous. */
    for (l = b->event && !b->different_events ? b->event->first : NULL; l; l = l->next) {
        if (!equal(l->key, "AddReg"))
            continue;
        if (b->event_reg) {
            b->event_reg = NULL;
            break;
        }
        b->event_reg = l;
    }
    for (s = in->queue; s; s = s->queued) {
        if (s->kind == COPYLIST) {
            vendor = get(&b->vendor_lists, s->name);
            for (l = s->first; l; l = l->next)
                if (l != vendor && equal(resolved(in, l, *field(l, 1) ? 1 : 0), b->source_image))
                    return wkn6_refuse(in, "WKN6 vendor source has another copy destination: ", l->raw);
            if (vendor && !wkn6_rename_copy(in, b, s, vendor))
                return 0;
        }
    }
    for (s = in->queue; s; s = s->queued) {
        copies = 0;
        for (l = s->first; l && (s->kind == ADDREG || s->kind == OTHER); l = l->next) {
            if (!split(in, l))
                return 0;
            if (s->kind == ADDREG) {
                if (!wkn6_registry(in, b, s, l))
                    return 0;
            } else if (equal(l->key, "AddService") ||
                       (equal(l->key, "KmdfService") && wkn6_keeps_kmdf(in->run))) {
                if (!wkn6_service_reference(in, b, s, l))
                    return 0;
            } else if (equal(l->key, "CopyFiles") && !wkn6_copy_directive(in, b, s, l, &copies)) {
                return 0;
            }
        }
        if ((s->install_role && copies != 1) || (!s->install_role && copies))
            return wkn6_refuse(in, "WKN6 requires one vendor copy per device install: ", s->name);
    }
    return 1;
}

static int wkn6_finish(Inf *in, Wkn6Binding *b)
{
    Section *s, *reg;
    Line *l;
    size_t i;
    const char *key, *out, *reg_name;
    for (i = 0; i < 2; ++i) {
        Line *vendor = NULL;
        s = in->sources[i];
        if (i && s == in->sources[0])
            continue;
        for (l = s ? s->first : NULL; l; l = l->next) {
            if (!split(in, l))
                return 0;
            key = value(in, l->key);
            if (wkn6_reserved(key))
                return wkn6_refuse(in, "WKN6 reserved SourceDisksFiles name: ", key);
            if (equal(key, b->source_image))
                vendor = l;
        }
        if (vendor &&
            (!wkn6_edit(in, s, vendor, with_fields(in, b->leaf, vendor->fields, vendor->count)) ||
             /* The disk ID and subdirectory only: a size field is the vendor image's. */
             !wkn6_append(in, s, with_fields(in, b->loader, vendor->fields,
                                             vendor->count < 2 ? vendor->count : 2))))
            return 0;
    }
    reg_name = join(&in->mem, b->name, "", ".Parameters");
    if (!reg_name || section(in, reg_name))
        return wkn6_refuse(in, "WKN6 parameter section name collision: ", b->service->name);
    s = b->service;
    if (!wkn6_edit(in, s, b->type, "ServiceType = 1") ||
        !wkn6_edit(in, s, b->start, "StartType = 3") ||
        !wkn6_edit(in, s, b->binary, join(&in->mem, "ServiceBinary = %12%\\", "", b->loader)))
        return 0;
    if (b->reg) {
        const char **fields = allocate(&in->mem, (b->reg->count + 1) * sizeof(*fields));
        size_t n = 0;
        if (!fields)
            return 0;
        for (i = 0; i < b->reg->count; ++i)
            if (*resolved(in, b->reg, i))
                fields[n++] = field(b->reg, i);
        fields[n++] = reg_name;
        out = with_fields(in, b->reg->key, fields, n);
        if (!wkn6_edit(in, s, b->reg, out))
            return 0;
    } else if (!wkn6_append(in, s, join(&in->mem, "AddReg = ", "", reg_name))) {
        return 0;
    }
    reg = new_section(in, reg_name);
    out = join(&in->mem, "HKR,Parameters,WkNdis6Image,0,\"", b->leaf, "\"");
    if (!reg || !wkn6_append(in, reg, out))
        return 0;
    out = join(&in->mem, "HKR,Parameters,WkNdis6Conversion,2,\"", b->name, "\"");
    if (!wkn6_append(in, reg, out))
        return 0;
    out = join(&in->mem, "HKR,Parameters,WkNdis6Loader,0,\"", b->loader, "\"");
    if (!wkn6_append(in, reg, out))
        return 0;
    out = join(&in->mem, "HKR,Parameters,WkNdis6LoaderSha256,0,\"", in->run->wkn6_loader_sha, "\"");
    if (!wkn6_append(in, reg, out))
        return 0;
    if (!b->different_events && b->event_rows == 1 && b->owned_event) {
        out = b->owned_event == 1 ? "HKR,Parameters,WkNdis6Event,0x10003,1" :
                                    "HKR,Parameters,WkNdis6Event,0x10003,2";
        if (!wkn6_append(in, reg, out))
            return 0;
    }
    enqueue(in, reg, ADDREG);
    note(in->run, 0, "WKN6 associated service: ", b->name);
    note(in->run, 0, "WKN6 vendor image: ", b->leaf);
    note(in->run, 0, "WKN6 loader copy: ", b->loader);
    note(in->run, 0, "WKN6 install: in Device Manager, update the adapter's driver, "
         "choose Have Disk and select ", in->inf);
    return 1;
}

static int wkn6_bind(Inf *in, const char *sha)
{
    Wkn6Binding binding;
    Section *s;
    memset(&binding, 0, sizeof(binding));
    if (!in->net)
        return wkn6_refuse(in, "WKN6 requires a network INF: ", in->inf);
    for (s = in->first; s; s = s->next)
        if (!wkn6_fold_section(in, s))
            return 0;
    for (s = in->queue; s; s = s->queued)
        if (s->install_role && !wkn6_service(in, &binding, s))
            return 0;
    if (!binding.service || !wkn6_closure(in))
        return 0;
    for (s = in->queue; s; s = s->queued)
        if (s->kind == COPYLIST && !wkn6_copy_list(in, &binding, s))
            return 0;
    return wkn6_media(in, &binding, sha) &&
           wkn6_references(in, &binding) && wkn6_finish(in, &binding);
}

/* Passes over the queue writing sections again after a change of kind; a
 * list section's lines lead to no other section, so two passes suffice for
 * every INF the rules accept, and more means the kinds do not settle. */
#define REWRITE_PASSES 8

/* W23 on 9x: every 8.3 file name the INF gives (copy lists and their
 * sources, CopyFiles=@ files, [SourceDisksFiles] keys, the catalog and the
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
                    in->wkn6_probe = 1;
                    cabinet = disk ? tag_cabinet(in, disk, value(in, field(disk, 3)), &tagpath) : 0;
                    in->wkn6_probe = 0;
                    if (cabinet > 0) {
                        name = slice(&r->mem, names[0], strlen(names[0]));
                        if (!name || !put(&r->mem, &r->short83, name, (void *)name))
                            return 0;
                        note(r, 1, "W23 cabinet member keeps its long name: ", name);
                    }
                }
            } else if (equal(l->key, "ServiceBinary")) {
                names[0] = basename_of(value(in, field(l, 0)));
            } else if (equal(s->name, "Version") && starts(l->key, "CatalogFile")) {
                names[0] = value(in, field(l, 0));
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
    }
    class_line = lookup(&in, version, "Class");
    class_name = class_line ? value(&in, field(class_line, 0)) : "";
    in.net = equal(class_name, "Net");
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
    if (!in.models && r->wkn6 && r->x64) {
        note(r, 1, "WKN6 needs an amd64 (NTamd64) models section for x64; not written: ", rel);
        ok = 1;
        goto done;
    }
    if (!in.models) {
        note(r, 1, r->x64 ? "S4 this INF has no models for x64: " :
                            "S4 this INF has no models for x86: ", rel);
        ok = 1;
        goto done;
    }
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
    if (r->wkn6 && !wkn6_bind(&in, sha))
        goto done;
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
        if (in.ndis6 && (output.n > INF_BYTES_9X || lines > INF_LINES_9X ||
                         (r->os == ME && headers > INF_SECTIONS_ME))) {
            r->refusal = "NDIS 6 converted INF exceeds the SETUPX package limits."
                         SETUPX_DEVICE_ADVICE;
            goto done;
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
    ok = 1;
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
        r->register_slot = 0;
        if (!pe_imports(r, &p, f))
            note(r, 1, "I1 malformed PE import directory: ", f->path);
        if (r->register_slot && (r->os == W98SE || r->os == ME || r->os == W2K) &&
            registers_51(&p, r->register_slot)) {
            note(r, 1, "W16 possible NDIS 5.1 registration: its code stores 5 and 1 before "
                 "calling NdisMRegisterMiniport (a 5.0 retry is not looked for); the "
                 "system's NDIS 5.0 refuses 5.1, so if the adapter does not start, adopt it: ",
                 f->path);
            r->adopt_possible = 1;
        }
    }
    if (r->adopt && (r->os == W98SE || r->os == ME || r->os == W2K))
        note(r, 1, "W16 adoption: ", r->os == W2K ?
             "HOSTCTL ndis51 adopt SERVICE" : "HOSTCTL ndis51 adopt NNNN");
    else if (r->adopt_possible)
        note(r, 1, "W16 if the adapter does not start: ", r->os == W2K ?
             "HOSTCTL ndis51 adopt SERVICE" : "HOSTCTL ndis51 adopt NNNN");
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
            if (r->wkn6 && wkn6_loader_leaf(item->rel))
                return wkn6_refuse_run(r, "WKN6 reserved package file: ", rel);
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
                  "[/out DIR] [/inf NAME] [/report FILE] [/unicode] [/quiet] [/WKN6]\r\n"
                  "         [/device:ID]... | /devices\r\n");
    r->io->output(r->io->context, "/WKN6 binds an NDIS 6 miniport through the WINWDM loader "
                  "on Windows XP SP3 or Windows 2000 SP4 x86.\r\n");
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

static const char *default_out(Run *r)
{
    const char *stem, *base, *path;
    int exists;
    unsigned long i;
    char suffix[32];
    if (!*basename_of(r->input))
        return NULL;
    stem = join(&r->mem, r->input, "-", InfConvTargets[r->os].id);
    if (!stem)
        return NULL;
    base = join(&r->mem, stem, "-", r->x64 ? "x64" : "x86");
    if (!base)
        return NULL;
    for (i = 1; i != 0; ++i) {
        path = base;
        if (i > 1) {
            sprintf(suffix, "%lu", i);
            path = join(&r->mem, base, "-", suffix);
            if (!path)
                return NULL;
        }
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
        if (equal(argv[i], "/WKN6") && !r->wkn6) {
            r->wkn6 = 1;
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
    if (r->wkn6 && r->os != XP && r->os != WS03 && (r->x64 || r->os != W2K))
        return fail(r, "/WKN6 requires a Windows 2000 x86, XP or Server 2003 target.\r\n");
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
    if (r->profile >= 6 && r->profile <= 8)
        line(&r->report, "I2 9x NDIS export names are inferred from NDIS.VXD.");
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
    if (!report_path || get(&r->files, "INFCONV.TXT") || get(&r->files, "INFCONV.LOG"))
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
    logv(r, "exit", number, (char *)NULL);
    if (r->log.failed || !write_file(r, "INFCONV.LOG", r->log.s, r->log.n)) {
        r->logged = 1;
        return fail(r, "Could not write the debug log.\r\n");
    }
    r->logged = 1;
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
    /* Every package copy borrows the same loader buffer from the run. */
    for (f = r.first; f; f = f->next) {
        if (r.wkn6_loader && f->data == r.wkn6_loader)
            continue;
        if (f->from_io)
            io->release(io->context, f->data);
        else
            free((void *)f->data);
    }
    if (r.wkn6_loader)
        io->release(io->context, r.wkn6_loader);
    if (missing && result != 2)
        *missing = r.missing.s;
    else
        free(r.missing.s);
    free(r.report.s);
    free(r.console.s);
    free(r.log.s);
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
