/* HOSTCTL's INF reader and registry settings listing.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HOSTCTL_INF_H
#define HOSTCTL_INF_H

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* The reader's allocations; a host test may route them through its own. */
#ifndef INF_MALLOC
#define INF_MALLOC malloc
#endif
#ifndef INF_REALLOC
#define INF_REALLOC realloc
#endif
#ifndef INF_FREE
#define INF_FREE free
#endif

/* The includer provides streams through stdio.h or the kit's wkrt.h. */
typedef enum { INF_SZ, INF_EXPAND_SZ, INF_MULTI_SZ, INF_DWORD, INF_BINARY } INFTYPE;

/* What the sweep of the no-clobber markers needs beside INFOPS; a target
 * without it (the /parse listing) is not swept. */
enum { INF_ENTRY_NONE, INF_ENTRY_READ, INF_ENTRY_LONG, INF_ENTRY_FAILED };
typedef struct {
    void *(*open)(void *context, void *parent, const char *name);   /* NULL: absent, or a failure counted */
    int (*value)(void *context, void *key, int index, char *name, int capacity);
    int (*key)(void *context, void *key, int index, char *name, int capacity);
    int (*holds)(void *context, void *key, const char *name, int isKey);    /* found by this name; -1 failed */
    void (*removeKey)(void *context, void *parent, const char *name);
} INFMARKOPS;

typedef struct {
    void *context;
    void *(*create)(void *context, void *parent, const char *name);
    void (*set)(void *context, void *key, const char *name, INFTYPE type,
                const void *data, size_t size);
    void (*remove)(void *context, void *key, const char *name);
    void (*close)(void *context, void *key);
    void (*section)(void *context, const char *id, const char *section);
    /* The last three may be NULL. */
    int (*failures)(void *context);     /* creates, sets, removals and marker calls that failed so far */
    void (*note)(void *context, const char *text);
    const INFMARKOPS *markers;
} INFOPS;

enum { INF_OK, INF_OPEN, INF_READ, INF_MEMORY };
#define INF_NO_SECTION ((size_t)-1)

typedef struct {
    char *text;
    char **line;
    size_t count;
} INFFILE;

static int infNicmp(const char *a, const char *b, size_t n)
{
    while (n--) {
        int diff = toupper((unsigned char)*a) - toupper((unsigned char)*b);
        if (diff || !*a) return diff;
        ++a;
        ++b;
    }
    return 0;
}

static int infIcmp(const char *a, const char *b)
{
    return infNicmp(a, b, (size_t)-1);
}

/* the next PCI\VEN_, USB\VID_ or USB\CLASS_ ID in an upper-cased line */
static char *nextId(char *p)
{
    char *a = strstr(p, "PCI\\VEN_"), *b = strstr(p, "USB\\VID_"), *c = strstr(p, "USB\\CLASS_"), *best = a;
    if (b && (!best || b < best)) best = b;
    if (c && (!best || c < best)) best = c;
    return best;
}

/* The HardwareIds value being built: used bytes of strings, each with its
 * NUL, and the list's closing NUL at multi[used]. */
typedef struct { char *multi; int used, capacity; } IDLIST;

static void addId(IDLIST *l, const char *id)
{
    int n = (int)strlen(id), i;
    for (i = 0; i < l->used; i += (int)strlen(l->multi + i) + 1) if (!strcmp(l->multi + i, id)) return;
    if (l->used + n + 2 < l->capacity) { strcpy(l->multi + l->used, id); l->used += n + 1; }
    l->multi[l->used] = 0;
}

/* The IDs of one piece of a line, which is upper-cased in place. */
static void infIdsLine(char *line, IDLIST *l)
{
    {
        char *p;
        for (p = line; *p; ++p) *p = (char)toupper((unsigned char)*p);
        p = line;
        while ((p = nextId(p)) != NULL) {
            char id[128];
            int n = 0;
            while (p[n] && p[n] != ',' && p[n] != ' ' && p[n] != '\t' && p[n] != '\r' && p[n] != '\n' && p[n] != ';' && n < 127) {
                id[n] = (char)toupper((unsigned char)p[n]);
                ++n;
            }
            id[n] = 0;
            addId(l, id);
            p += n;
            if (!*p) break;
        }
    }
}

/* Collects every PCI and USB hardware ID of an INF (models of all sections)
 * from its text as read, in the pieces a 512-byte line read gives. Kept
 * beside the models walk of infHoldFile because it also finds the IDs of
 * decorated models sections, which an existing installation may rely on. */
static void infTextIds(const char *text, size_t size, IDLIST *l)
{
    char line[512];
    size_t at = 0;
    while (at < size) {
        size_t n = 0;
        while (n < sizeof(line) - 1 && at < size) {
            char c = text[at++];
            line[n++] = c;
            if (c == '\n') break;
        }
        line[n] = 0;
        infIdsLine(line, l);
    }
}

/* ------------------------------------------------------- INF AddReg import
 * For every hardware ID of the INF's models the HKR entries of the install
 * section's AddReg sections (driver key), of its .HW section (hardware key)
 * and of its .Interfaces AddInterface sections (per reference string) are
 * stored under Drivers\<NAME>\AddReg\<ID>, with the DWORD Function telling
 * the host whether NAME is the device's function driver or is installed
 * on it otherwise (an upper filter). The host copies them to the device
 * when it starts it. NT decorations (.NTX86, .NT) are preferred like
 * Windows 2000 setup does. */
static void infFree(INFFILE *doc)
{
    INF_FREE(doc->line);
    INF_FREE(doc->text);
    doc->line = NULL;
    doc->text = NULL;
    doc->count = 0;
}

static char **infGrowLines(char **line, size_t capacity, size_t next)
{
#ifdef WKRT_H
    /* The kit's NT 3.1 runtime allocates and frees whole blocks. */
    char **larger = INF_MALLOC(next * sizeof(*line));
    if (larger) {
        if (capacity) memcpy(larger, line, capacity * sizeof(*line));
        INF_FREE(line);
    }
    return larger;
#else
    (void)capacity;
    return INF_REALLOC(line, next * sizeof(*line));
#endif
}

/* Reads the whole file into doc->text; *size is the number of bytes read. */
static int infReadText(FILE *f, INFFILE *doc, size_t *size)
{
    long n;
    memset(doc, 0, sizeof(*doc));
    *size = 0;
    if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET))
        return INF_READ;
    if ((unsigned long)n >= (size_t)-1) return INF_MEMORY;
    doc->text = INF_MALLOC((size_t)n + 1);
    if (!doc->text) return INF_MEMORY;
    *size = fread(doc->text, 1, (size_t)n, f);
    if (ferror(f)) {
        infFree(doc);
        return INF_READ;
    }
    doc->text[*size] = 0;
    return INF_OK;
}

/* Cuts doc->text into its lines in place: comments and the blanks around a
 * line removed, empty lines dropped, and a line whose last character is a
 * backslash outside quotes joined with the next, as Windows' setup reads it.
 * On failure doc is freed. */
static int infSplit(INFFILE *doc)
{
    size_t capacity = 0;
    char *p, *q;
    for (q = doc->text; *q;) {
        char *e;
        int more;
        while (*q == ' ' || *q == '\t') ++q;
        p = e = q;
        do {                                        /* the pieces of one line, moved together */
            char *piece = e;
            int quoted = 0, comment = 0;
            for (; *q && *q != '\n'; ++q) {
                if (*q == '"') quoted = !quoted;
                if (*q == ';' && !quoted) comment = 1;
                if (!comment) *e++ = *q;
                else quoted = 0;
            }
            if (*q) ++q;
            while (e > piece && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) --e;
            more = e > piece && e[-1] == '\\' && !quoted && *q;
            if (more) {
                --e;
                while (*q == ' ' || *q == '\t') ++q;
            }
        } while (more);
        *e = 0;                                     /* before q, or the text's own end */
        if (*p) {
            if (doc->count == capacity) {
                size_t limit = (size_t)-1 / sizeof(*doc->line);
                size_t next = capacity > limit / 2 ? limit : (capacity ? capacity * 2 : 256);
                char **line = next > capacity ? infGrowLines(doc->line, capacity, next) : NULL;
                if (!line) {
                    infFree(doc);
                    return INF_MEMORY;
                }
                doc->line = line;
                capacity = next;
            }
            doc->line[doc->count++] = p;
        }
    }
    return INF_OK;
}

/* Returns the index of the first line after [name], or INF_NO_SECTION. */
static size_t infSection(const INFFILE *doc, const char *name)
{
    size_t i;
    for (i = 0; i < doc->count; ++i)
        if (doc->line[i][0] == '[') {
            char *e = strchr(doc->line[i], ']');
            if (e && (size_t)(e - doc->line[i] - 1) == strlen(name) && !infNicmp(doc->line[i] + 1, name, strlen(name))) return i + 1;
        }
    return INF_NO_SECTION;
}

/* Copies a field, expanding %strings% and removing quotes. */
static void infExpand(const INFFILE *doc, const char *in, int length, char *out, int capacity)
{
    int n = 0, i;
    for (i = 0; i < length && n + 1 < capacity;) {
        if (in[i] == '"') { ++i; continue; }
        if (in[i] == '%') {
            int j = i + 1;
            size_t k, s;
            while (j < length && in[j] != '%') ++j;
            if (j < length && j > i + 1 && (s = infSection(doc, "Strings")) != INF_NO_SECTION) {
                for (k = s; k < doc->count && doc->line[k][0] != '['; ++k)
                    if (!infNicmp(doc->line[k], in + i + 1, j - i - 1)) {
                        char *v = doc->line[k] + (j - i - 1);
                        while (*v == ' ' || *v == '\t') ++v;
                        if (*v == '=') {
                            ++v;
                            while (*v == ' ' || *v == '\t') ++v;
                            while (*v && n + 1 < capacity) { if (*v != '"') out[n++] = *v; ++v; }
                            break;
                        }
                    }
                i = j + 1;
                continue;
            }
        }
        out[n++] = in[i++];
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) --n;
    out[n] = 0;
    for (i = 0; out[i] == ' ' || out[i] == '\t'; ++i) ;
    if (i) memmove(out, out + i, strlen(out + i) + 1);
}

/* Splits "a, b, c" (respecting quotes) into expanded fields. */
static int infFields(const INFFILE *doc, const char *line, char fields[][256], int max)
{
    int count = 0, quoted = 0;
    const char *start = line, *p;
    for (p = line;; ++p) {
        if (*p == '"') quoted = !quoted;
        if ((*p == ',' && !quoted) || !*p) {
            if (count < max) infExpand(doc, start, (int)(p - start), fields[count++], 256);
            if (!*p) break;
            start = p + 1;
        }
    }
    return count;
}

/* Expands the field at *at and moves on to the next one; 0 past the last. */
static int infFieldNext(const INFFILE *doc, const char **at, char *out, int capacity)
{
    const char *start = *at, *p;
    int quoted = 0;
    if (!start) return 0;
    for (p = start; *p && (*p != ',' || quoted); ++p) if (*p == '"') quoted = !quoted;
    infExpand(doc, start, (int)(p - start), out, capacity);
    *at = *p ? p + 1 : NULL;
    return 1;
}

/* Value of "key = value" in a section (first match), expanded. */
static int infValue(const INFFILE *doc, size_t section, const char *key, char *out)
{
    size_t i;
    for (i = section; i < doc->count && doc->line[i][0] != '['; ++i) {
        char *eq = strchr(doc->line[i], '=');
        if (!eq) continue;
        infExpand(doc, doc->line[i], (int)(eq - doc->line[i]), out, 256);
        if (!infIcmp(out, key)) { infExpand(doc, eq + 1, (int)strlen(eq + 1), out, 1024); return 1; }
    }
    return 0;
}

static void infDword(const INFOPS *ops, void *key, const char *name, unsigned long value)
{
    unsigned char data[4];
    int i;
    for (i = 0; i < 4; ++i) data[i] = (unsigned char)(value >> (8 * i));
    ops->set(ops->context, key, name, INF_DWORD, data, sizeof(data));
}

/* Finds the install section to use: NTX86, NT or undecorated. */
static size_t infInstall(const INFFILE *doc, const char *base, const char *suffix, char *chosen)
{
    static const char *decorations[] = { ".NTX86", ".NT", "" };
    int i;
    for (i = 0; i < 3; ++i) {
        size_t s;
        sprintf(chosen, "%s%s%s", base, decorations[i], suffix);
        s = infSection(doc, chosen);
        if (s != INF_NO_SECTION) return s;
    }
    return INF_NO_SECTION;
}

/* Every /inf INF of a command, read and held before the command changes
 * anything, with the key path the import builds its IDs' keys in. */
typedef struct {
    INFFILE doc;
    const char *path;
} INFHELDFILE;

typedef struct {
    INFHELDFILE *inf;           /* in argument order */
    int count;
    const char *name;           /* the hosted driver's NAME */
    char *idPath;               /* <drivers><NAME>\AddReg\ and room for an ID */
    int noWinmm;                /* /nowinmm */
} INFHELD;

#include "hostctl_noclobber.h"

/* Calls visit with the install section and each hardware ID of every models
 * section [Manufacturer] names, as infModelNext finds them. */
typedef void (*INFVISIT)(const char *install, const char *id, void *context);

static void infModels(const INFFILE *doc, INFVISIT visit, void *context)
{
    static INFMODEL w;
    for (infModelFirst(&w, doc); infModelNext(&w);) visit(w.f[0], w.f[w.field], context);
}

static void collectId(const char *install, const char *id, void *context)
{
    (void)install;
    addId((IDLIST *)context, id);
}

/* ------------------------------------------------------ INF data files
 * The data files an INF's install sections copy to System32\Drivers (dirid
 * 12, no subdirectory), such as the tables a wireless driver opens by name.
 * Only data extensions count; images, INFs and catalogs are never
 * returned. Include= and Needs= are not followed. Each file is visited once
 * with its destination name, its source name and a result code: copied
 * (INF_DATA_COPY), sent by the INF to another directory (INF_DATA_ELSEWHERE,
 * with the dirid and whether a subdirectory is named), or not copyable
 * because of its name (INF_DATA_BADNAME, INF_DATA_TOOLONG) or because the
 * list is longer than the reader keeps (INF_DATA_TOOMANY). A file named by
 * several lists is visited once, as copied when any list copies it. A name
 * too long to keep is never taken for a shorter name. Among the first 32,
 * it is visited by its first 63 characters. Files past the first 32 are
 * visited as they are found, before the others, with too-long names visited
 * whole. Past 64, only the first of them is named. */
enum { INF_DATA_COPY = 1, INF_DATA_ELSEWHERE = 0, INF_DATA_BADNAME = -1, INF_DATA_TOOLONG = -2,
       INF_DATA_TOOMANY = -3 };

typedef void (*INFDATAVISIT)(const char *dest, const char *source, int result, int dirid, int subdir,
                             void *context);

typedef struct {
    const INFFILE *doc;
    int count;
    char dest[32][64];
    char source[32][64];
    int result[32], dirid[32], subdir[32], longDest[32];
    char over[32][64];                  /* files past the first 32, each named once */
    int overLong[32], overCount, overFull;
    INFDATAVISIT visit;
    void *context;
} INFDATA;

static int infDataExtension(const char *name)
{
    static const char *const allowed[] = { ".txt", ".bin", ".dat", ".ini", ".cfg", ".fw", ".hex" };
    const char *dot = strrchr(name, '.');
    size_t i;
    if (!dot) return 0;
    for (i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i)
        if (!infIcmp(dot, allowed[i])) return 1;
    return 0;
}

/* CON, PRN, AUX, NUL, COM1-9, LPT1-9, CLOCK$, CONIN$, CONOUT$, with or
 * without an extension: Win32 opens the device for these in any folder. */
static int infDeviceName(const char *name)
{
    static const char *const devices[] = { "CON", "PRN", "AUX", "NUL", "CLOCK$", "CONIN$", "CONOUT$" };
    const char *dot = strchr(name, '.');
    size_t n = dot ? (size_t)(dot - name) : strlen(name), i;
    while (n && name[n - 1] == ' ') --n;
    for (i = 0; i < sizeof(devices) / sizeof(devices[0]); ++i)
        if (strlen(devices[i]) == n && !infNicmp(name, devices[i], n)) return 1;
    return n == 4 && (!infNicmp(name, "COM", 3) || !infNicmp(name, "LPT", 3)) && name[3] >= '1' && name[3] <= '9';
}

static int infPlainName(const char *name)
{
    size_t n = strlen(name);
    const char *p;
    if (!n || n >= 64 || name[n - 1] == '.' || name[n - 1] == ' ' || infDeviceName(name))
        return 0;
    for (p = name; *p; ++p)
        if ((unsigned char)*p < 0x20 || strchr("\\/:*?\"<>|", *p)) return 0;
    return 1;
}

/* The directory of a copy list: its DestinationDirs entry, else DefaultDestDir.
 * dirid is -1 when neither is there; plain is 0 when a subdirectory is named. */
static void infDestDir(const INFFILE *doc, const char *list, int *dirid, int *plain)
{
    static char dir[3][256], key[256];
    size_t d = infSection(doc, "DestinationDirs"), i;
    int defaultId = -1, defaultPlain = 1;
    *dirid = -1;
    *plain = 1;
    if (d == INF_NO_SECTION) return;
    for (i = d; i < doc->count && doc->line[i][0] != '['; ++i) {
        char *eq = strchr(doc->line[i], '=');
        int c;
        if (!eq) continue;
        infExpand(doc, doc->line[i], (int)(eq - doc->line[i]), key, 256);
        c = infFields(doc, eq + 1, dir, 3);
        if (c < 1) continue;
        if (list && !infIcmp(key, list)) {
            *dirid = atoi(dir[0]);
            *plain = c < 2 || !dir[1][0];
            return;
        }
        if (!infIcmp(key, "DefaultDestDir")) {
            defaultId = atoi(dir[0]);
            defaultPlain = c < 2 || !dir[1][0];
        }
    }
    *dirid = defaultId;
    *plain = defaultPlain;
}

static void infDataName(INFDATA *x, const char *dest, const char *source, int dirid, int plain)
{
    char key[64];
    size_t destLen = strlen(dest), sourceLen = strlen(source);
    int result, k, longDest = destLen >= sizeof(key);
    if (longDest || sourceLen >= sizeof(x->source[0])) result = INF_DATA_TOOLONG;
    else if (dirid != 12 || !plain) result = INF_DATA_ELSEWHERE;
    else if (!infPlainName(dest) || !infPlainName(source)) result = INF_DATA_BADNAME;
    else result = INF_DATA_COPY;
    if (longDest) destLen = sizeof(key) - 1;
    memcpy(key, dest, destLen);
    key[destLen] = 0;
    for (k = 0; k < x->count; ++k)
        if (x->longDest[k] == longDest && !infIcmp(x->dest[k], key)) break;
    if (k < x->count) {
        if (result != INF_DATA_COPY || x->result[k] == INF_DATA_COPY) return;
    } else if (x->count >= 32) {
        for (k = 0; k < x->overCount; ++k)
            if (x->overLong[k] == longDest && !infIcmp(x->over[k], key)) return;
        if (x->overCount < 32) {
            strcpy(x->over[x->overCount], key);
            x->overLong[x->overCount++] = longDest;
        } else if (x->overFull) return;
        else x->overFull = 1;
        x->visit(dest, source, longDest ? INF_DATA_TOOLONG : INF_DATA_TOOMANY, dirid, !plain, x->context);
        return;
    } else ++x->count;
    strcpy(x->dest[k], key);
    x->longDest[k] = longDest;
    if (sourceLen >= sizeof(x->source[k])) sourceLen = sizeof(x->source[k]) - 1;
    memcpy(x->source[k], source, sourceLen);
    x->source[k][sourceLen] = 0;
    x->result[k] = result;
    x->dirid[k] = dirid;
    x->subdir[k] = !plain;
}

static void infDataList(INFDATA *x, const char *list)
{
    static char f[3][256];
    const INFFILE *doc = x->doc;
    size_t s = infSection(doc, list), i;
    int dirid, plain;
    if (s == INF_NO_SECTION) return;
    infDestDir(doc, list, &dirid, &plain);
    for (i = s; i < doc->count && doc->line[i][0] != '['; ++i) {
        int c;
        if (doc->line[i][0] == '@' || strchr(doc->line[i], '=')) continue;
        c = infFields(doc, doc->line[i], f, 3);
        if (c < 1 || !f[0][0] || !infDataExtension(f[0])) continue;
        infDataName(x, f[0], c > 1 && f[1][0] ? f[1] : f[0], dirid, plain);
    }
}

static void infDataModel(const char *install, const char *id, void *context)
{
    INFDATA *x = (INFDATA *)context;
    static char chosen[300], names[16][256], value[1024];
    size_t s;
    int n, i;
    (void)id;
    s = infInstall(x->doc, install, "", chosen);
    for (; s != INF_NO_SECTION && s < x->doc->count && x->doc->line[s][0] != '['; ++s) {
        char *eq = strchr(x->doc->line[s], '=');
        if (!eq) continue;
        infExpand(x->doc, x->doc->line[s], (int)(eq - x->doc->line[s]), value, 256);
        if (infIcmp(value, "CopyFiles")) continue;
        n = infFields(x->doc, eq + 1, names, 16);
        for (i = 0; i < n; ++i) {
            if (names[i][0] == '@') {
                int dirid, plain;
                infDestDir(x->doc, NULL, &dirid, &plain);      /* @file goes to DefaultDestDir */
                if (infDataExtension(names[i] + 1))
                    infDataName(x, names[i] + 1, names[i] + 1, dirid, plain);
            } else infDataList(x, names[i]);
        }
    }
}

static void infDataFiles(const INFFILE *doc, INFDATAVISIT visit, void *context)
{
    static INFDATA x;
    int k;
    memset(&x, 0, sizeof(x));
    x.doc = doc;
    x.visit = visit;
    x.context = context;
    infModels(doc, infDataModel, &x);
    for (k = 0; k < x.count; ++k)
        visit(x.dest[k], x.source[k], x.result[k], x.dirid[k], x.subdir[k], context);
}

/* Reads the INF at path once into doc and adds its IDs to l: those of the
 * raw scan of infTextIds, then those of the models sections. The import
 * later works from doc, so both see the same content. */
static int infHoldFile(const char *path, INFFILE *doc, IDLIST *l)
{
    FILE *f = fopen(path, "rb");
    size_t size;
    int status;
    memset(doc, 0, sizeof(*doc));
    if (!f) return INF_OPEN;
    status = infReadText(f, doc, &size);
    fclose(f);
    if (status != INF_OK) return status;
    infTextIds(doc->text, size, l);
    status = infSplit(doc);
    if (status != INF_OK) return status;
    infModels(doc, collectId, l);
    return INF_OK;
}

/* Function value of service NAME for a device of this install section: 1
 * when an AddService line names NAME with SPSVCINST_ASSOCSERVICE (0x2), so
 * NAME is the device's function driver; 0 when NAME is installed for the
 * device without it, as a filter the .HW section names in UpperFilters; -1
 * when no line names NAME, which leaves the host's older assumption that
 * NAME is the function driver. Include= and Needs= are not followed: what
 * they pull in names other services (machine.inf's PCI_DRV names pci). */
static int infFunction(const INFFILE *doc, const char *install, const char *name)
{
    static char key[256], a[3][256], section[300];
    size_t i = infInstall(doc, install, ".Services", section);
    int function = -1;
    for (; i < doc->count && doc->line[i][0] != '['; ++i) {
        char *q = strchr(doc->line[i], '=');
        int c;
        if (!q) continue;
        infExpand(doc, doc->line[i], (int)(q - doc->line[i]), key, 256);
        if (infIcmp(key, "AddService")) continue;
        c = infFields(doc, q + 1, a, 3);
        if (c < 1 || infIcmp(a[0], name)) continue;
        if (c > 1 && (strtoul(a[1], NULL, 0) & 2)) function = 1;
        else if (function < 0) function = 0;
    }
    return function;
}

static void infRelease(INFHELD *held)
{
    int i;
    for (i = 0; i < held->count; ++i) infFree(&held->inf[i].doc);
    INF_FREE(held->inf);
    INF_FREE(held->idPath);
    memset(held, 0, sizeof(*held));
}

#define INF_DATA_SIZE 4096                  /* binary data and lists of strings are cut there */

/* The strings of the lines from last->first on that make the list of l's
 * name, each once, in data; its size with the closing NUL, *cut whether
 * strings are missing. */
static int infList(const INFLINES *l, size_t section, const INFLAST *last, char *data, int *cut)
{
    static INFLINES each;
    static char item[INF_NAME];
    int m = 0, k, b;
    *cut = 0;
    infLinesFirst(&each, l->doc, section, 4);
    while (!*cut && infLinesNext(&each) && each.number <= last->number) {
        const char *at = each.doc->line[each.line - 1];
        if (each.number < last->first || (each.number > last->first && !infAppends(each.flags)) ||
            !infSameName(each.f[1], l->f[1]) || !infSameName(each.f[2], l->f[2])) continue;
        for (b = 0; infFieldNext(each.doc, &at, item, sizeof(item)); ++b) {
            int n = (int)strlen(item) + 1;
            if (b < 4 || n == 1) continue;                      /* an empty string would end the list */
            for (k = 0; k < m && infIcmp(data + k, item); k += (int)strlen(data + k) + 1) ;
            if (k < m && each.number > last->first) continue;   /* there already */
            if (m + n >= INF_DATA_SIZE) { *cut = 1; break; }
            memcpy(data + m, item, n);
            m += n;
        }
    }
    data[m++] = 0;
    return m;
}

/* Writes what the AddReg sections that the install section at "section"
 * names give, below key: of each name the deciding line. */
static int infAddReg(INFIMPORT *x, int part, void *key, size_t section)
{
    static INFLINES l;
    static char data[INF_DATA_SIZE], item[INF_NAME];
    const INFOPS *ops = x->ops;
    int written = 0;
    infLinesFirst(&l, x->doc, section, 8);
    while (infLinesNext(&l)) {
        char (*f)[INF_NAME] = l.f;
        const char *at = l.doc->line[l.line - 1];
        INFLAST last;
        int b, m = 0, cut = 0;
        unsigned long flags = l.flags;
        int c = l.fields;
        void *sub;
        if (flags & INF_FLAG_KEYONLY) {
            if (f[1][0] && (sub = ops->create(ops->context, key, f[1])) != NULL) ops->close(ops->context, sub);
            continue;
        }
        if (part < INF_PARTS ? !infEffective(x, part, &l, &last) :
            !infScanLines(x->doc, section, f[1], f[2], &last) || last.number != l.number) continue;
        if (!f[1][0]) sub = key;                    /* RegCreateKey rejects an empty name */
        else if (!(sub = ops->create(ops->context, key, f[1]))) continue;
        if (flags & INF_FLAG_DELVAL) ops->remove(ops->context, sub, f[2]);
        else if ((flags & 0x10001) == 0x10001) {
            unsigned long v = 0;
            if (c == 5 && !strchr(f[4], ' ')) v = strtoul(f[4], NULL, 0);
            for (b = 4; b < c && b < 8; ++b) v |= (unsigned long)strtoul(f[b], NULL, 16) << (8 * (b - 4));
            if (c == 5) v = strtoul(f[4], NULL, 0);
            infDword(ops, sub, f[2], v);
        } else if (flags & 1) {
            for (b = 0; infFieldNext(x->doc, &at, item, sizeof(item)); ++b) {
                if (b < 4) continue;
                if (m == INF_DATA_SIZE) { cut = 1; break; }
                data[m++] = (char)strtoul(item, NULL, 16);
            }
            ops->set(ops->context, sub, f[2], INF_BINARY, data, m);
        } else {
            char *value = c > 4 ? f[4] : "";
            INFTYPE type = flags & 0x20000 ? INF_EXPAND_SZ : INF_SZ;
            if (flags & 0x10000) {
                m = infList(&l, section, &last, data, &cut);
                ops->set(ops->context, sub, f[2], INF_MULTI_SZ, data, m);
            } else ops->set(ops->context, sub, f[2], type, value, strlen(value) + 1);
        }
        if (sub != key) ops->close(ops->context, sub);
        ++written;
        if (part < INF_PARTS && infMarks(last.flags) && infPlainAscii(f[1]) && infPlainAscii(f[2])) ++x->kept;
        if (cut && infNotNoted(x, l.doc->line[l.line - 1])) {
            static char name[4 * INF_NAME];
            sprintf(infMessage, "INF settings: value \"%.700s\" is longer than %d bytes; the rest was not stored",
                    infShown(f[2], name), INF_DATA_SIZE);
            infTell(ops);
        }
    }
    if (l.over && infNotNoted(x, l.over)) {
        sprintf(infMessage, "INF settings: an AddReg line names more than %d sections; the rest were not read", INF_LIST);
        infTell(ops);
    }
    return written;
}

/* Phase B of the import: this model's settings. Only a name's effective
 * line is written, so that a replay during the import finds its old value or
 * its final one, never one in between. */
static void importId(INFIMPORT *x)
{
    const INFFILE *doc = x->doc;
    const INFOPS *ops = x->ops;
    const char *installName = x->install, *id = x->id;
    static char value[1024], section[300];
    size_t install;
    int w = 0, function;
    void *h = ops->create(ops->context, NULL, x->held->idPath);
    if (!h) return;
    install = infInstall(doc, installName, "", section);
    if (ops->section)
        ops->section(ops->context, id, install != INF_NO_SECTION ? section : NULL);
    if (infValue(doc, install, "AddReg", value)) {
        void *d = ops->create(ops->context, h, "Driver");
        if (d) { w += infAddReg(x, INF_DRIVER, d, install); ops->close(ops->context, d); }
    }
    install = infInstall(doc, installName, ".HW", section);
    if (infValue(doc, install, "AddReg", value)) {
        void *d = ops->create(ops->context, h, "Hardware");
        if (d) { w += infAddReg(x, INF_HARDWARE, d, install); ops->close(ops->context, d); }
    }
    install = infInstall(doc, installName, ".Interfaces", section);
    {
        size_t i;
        for (i = install; i < doc->count && doc->line[i][0] != '['; ++i) {
            char *q = strchr(doc->line[i], '=');
            static char a[4][256];
            void *d;
            if (!q) continue;
            infExpand(doc, doc->line[i], (int)(q - doc->line[i]), value, 256);
            if (infIcmp(value, "AddInterface") || infFields(doc, q + 1, a, 4) < 3) continue;
            sprintf(section, "Interfaces\\%s", a[1]);
            d = ops->create(ops->context, h, section);
            if (d) {
                size_t sub = infSection(doc, a[2]);
                if (infValue(doc, sub, "AddReg", value)) w += infAddReg(x, INF_PARTS, d, sub);
                ops->close(ops->context, d);
            }
        }
    }
    function = infFunction(doc, installName, x->held->name);
    if (function >= 0) {
        infDword(ops, h, "Function", (unsigned long)function);
        ++x->function[function];
    } else ops->remove(ops->context, h, "Function");
    /* The host answers the device's ClassName and ClassGuid from these. */
    install = infSection(doc, "Version");
    if (infValue(doc, install, "Class", value) && value[0])
        ops->set(ops->context, h, "Class", INF_SZ, value, strlen(value) + 1);
    else ops->remove(ops->context, h, "Class");
    if (infValue(doc, install, "ClassGUID", value) && value[0])
        ops->set(ops->context, h, "ClassGuid", INF_SZ, value, strlen(value) + 1);
    else ops->remove(ops->context, h, "ClassGuid");
    ops->close(ops->context, h);
    x->values += w;
    ++x->ids;
}

/* Stores the AddReg settings of every held INF through ops, in three phases
 * (design record 0188, section 3.2): the markers of the no-clobber values,
 * then the values, then the removal of the markers no line asks for. A
 * replay by the host can read the settings at any moment of it, so nothing
 * is written after a marker that failed, and no marker goes before every
 * value is in place. It reads no file and allocates nothing. Returns 0, or
 * 1 when a write failed, which is told through ops->note. */
static int infImportHeld(const INFHELD *held, const INFOPS *ops, FILE *summary)
{
    static INFIMPORT x;
    static INFMODEL w;
    int i, before, failed = 0;
    memset(&x, 0, sizeof(x));
    x.held = held;
    x.ops = ops;
    if (held->count) x.idPart = held->idPath + strlen(held->idPath);
    infPlan(&x);

    before = infFailures(ops);
    for (i = 0; i < held->count; ++i)
        for (infModelFirst(&w, &held->inf[i].doc); infModelNext(&w); ++x.visit) {
            infVisit(&x, &w);
            infMarkModel(&x);
        }
    failed = infFailures(ops) - before;
    if (failed) {
        sprintf(infMessage, "INF settings: %d marker write(s) failed; no INF setting was changed, the driver files "
                "and service values are installed; run the install again", failed);
        infTell(ops);
        goto done;
    }

    for (i = 0, x.visit = 0; i < held->count; ++i) {
        x.values = x.kept = x.ids = x.function[0] = x.function[1] = 0;
        for (infModelFirst(&w, &held->inf[i].doc); infModelNext(&w); ++x.visit) {
            infVisit(&x, &w);
            importId(&x);
        }
        if (summary)
            fprintf(summary, "INF settings: %d value(s) for %d hardware ID(s) of %s; Function 1 for %d, Function 0 for %d; "
                    "no-clobber %d\n",
                    x.values, x.ids, held->inf[i].path, x.function[1], x.function[0], x.kept);
    }
    failed = infFailures(ops) - before;
    if (failed) {
        sprintf(infMessage, "INF settings: %d setting write(s) failed; no marker was removed; run the install again", failed);
        infTell(ops);
        goto done;
    }

    for (i = 0, x.visit = 0; ops->markers && i < held->count; ++i)
        for (infModelFirst(&w, &held->inf[i].doc); infModelNext(&w); ++x.visit) {
            infVisit(&x, &w);
            if (!infLaterModel(&x) && infSweepModel(&x)) failed = 1;
        }
done:
    if (x.idPart) *x.idPart = 0;
    return failed != 0;
}

typedef struct { FILE *out; int failed; } INFPRINT;

static void *infPrintCreate(void *context, void *parent, const char *name)
{
    INFPRINT *print = context;
    const char *prefix = parent ? parent : "HKLM";
    char *path = malloc(strlen(prefix) + strlen(name) + 2);
    if (path) sprintf(path, "%s\\%s", prefix, name);
    else print->failed = 1;
    return path;
}

static void infPrintString(FILE *out, const unsigned char *text, size_t size)
{
    size_t i;
    fputs("\"", out);
    for (i = 0; i < size; ++i) {
        unsigned c = text[i];
        if (c == '"' || c == '\\') fprintf(out, "\\%c", c);
        else if (c < ' ' || c > '~') fprintf(out, "\\x%02X", c);
        else fprintf(out, "%c", c);
    }
    fputs("\"", out);
}

static void infPrintSet(void *context, void *key, const char *name, INFTYPE type,
                        const void *data, size_t size)
{
    static const char *types[] = {"REG_SZ", "REG_EXPAND_SZ", "REG_MULTI_SZ", "REG_DWORD", "REG_BINARY"};
    FILE *out = ((INFPRINT *)context)->out;
    const unsigned char *bytes = data;
    size_t i;
    fprintf(out, "  %s | ", (const char *)key);
    infPrintString(out, (const unsigned char *)name, strlen(name));
    fprintf(out, " | %s | ", types[type]);
    if (type == INF_DWORD) {
        unsigned long value = 0;
        for (i = 0; i < size; ++i) value |= (unsigned long)bytes[i] << (8 * i);
        fprintf(out, "%lu", value);
    } else if (type == INF_BINARY) {
        for (i = 0; i < size; ++i) fprintf(out, "%s%02X", i ? " " : "", (unsigned)bytes[i]);
    } else if (type == INF_MULTI_SZ) {
        fputs("[", out);
        for (i = 0; i + 1 < size;) {
            size_t n = strlen((const char *)bytes + i);
            if (i) fputs(", ", out);
            infPrintString(out, bytes + i, n);
            i += n + 1;
        }
        fputs("]", out);
    } else infPrintString(out, bytes, size - 1);
    fputs("\n", out);
}

static void infPrintRemove(void *context, void *key, const char *name)
{
    FILE *out = ((INFPRINT *)context)->out;
    fprintf(out, "  %s | ", (const char *)key);
    infPrintString(out, (const unsigned char *)name, strlen(name));
    fputs(" | delete\n", out);
}

static void infPrintClose(void *context, void *key)
{
    (void)context;
    free(key);
}

static void infPrintSection(void *context, const char *id, const char *section)
{
    fprintf(((INFPRINT *)context)->out, "%s: install section %s\n", id, section ? section : "(none)");
}

static void infPrintNote(void *context, const char *text)
{
    fprintf(((INFPRINT *)context)->out, "%s\n", text);
}

static void infPrintIds(FILE *out, const IDLIST *ids)
{
    int i;
    for (i = 0; i < ids->used; i += (int)strlen(ids->multi + i) + 1)
        fprintf(out, "  hardware ID %s\n", ids->multi + i);
}

enum { INF_ARG_ID, INF_ARG_FILE, INF_ARG_QUIRKS, INF_ARG_PARSE, INF_ARG_NOWINMM };

static int infNextArg(int argc, char **argv, int *i)
{
    const char *arg = argv[*i];
    if (*i + 1 < argc && !infIcmp(arg, "/inf")) { ++*i; return INF_ARG_FILE; }
    if (*i + 1 < argc && !infIcmp(arg, "/quirks")) { ++*i; return INF_ARG_QUIRKS; }
    if (!infIcmp(arg, "/parse")) return INF_ARG_PARSE;
    if (!infIcmp(arg, "/nowinmm")) return INF_ARG_NOWINMM;
    return INF_ARG_ID;
}

static int infParseRequested(int argc, char **argv)
{
    int i;
    for (i = 4; i < argc; ++i)
        if (infNextArg(argc, argv, &i) == INF_ARG_PARSE) return 1;
    return 0;
}

static int infReportError(const char *path, int status)
{
    fprintf(stderr, "Cannot %s INF %s%s\n", status == INF_OPEN ? "open" : "read",
            path, status == INF_MEMORY ? " (out of memory)" : "");
    return 1;
}

/* Reads and holds every /inf INF of the command line once, collecting the
 * hardware IDs of the INFs and of the line and the /quirks value. On a
 * failure the error is reported, nothing is held and 1 is returned. */
static int infHoldArgs(int argc, char **argv, const char *drivers, INFHELD *held,
                       IDLIST *ids, unsigned long *quirks)
{
    int i, files = 0;
    memset(held, 0, sizeof(*held));
    for (i = 4; i < argc; ++i)
        if (infNextArg(argc, argv, &i) == INF_ARG_FILE) ++files;
    if (files) {
        held->inf = INF_MALLOC((size_t)files * sizeof(*held->inf));
        if (held->inf)
            held->idPath = INF_MALLOC(strlen(drivers) + strlen(argv[2]) + sizeof("\\AddReg\\") + 256);
        if (!held->idPath) {
            for (i = 4; i < argc; ++i)
                if (infNextArg(argc, argv, &i) == INF_ARG_FILE) break;
            infRelease(held);
            return infReportError(argv[i], INF_MEMORY);
        }
        sprintf(held->idPath, "%s%s\\AddReg\\", drivers, argv[2]);
    }
    held->name = argv[2];
    for (i = 4; i < argc; ++i) {
        int option = infNextArg(argc, argv, &i);
        if (option == INF_ARG_FILE) {
            int status = infHoldFile(argv[i], &held->inf[held->count].doc, ids);
            if (status != INF_OK) {
                infRelease(held);
                return infReportError(argv[i], status);
            }
            held->inf[held->count++].path = argv[i];
        } else if (option == INF_ARG_NOWINMM) held->noWinmm = 1;
        else if (option == INF_ARG_QUIRKS) *quirks = strtoul(argv[i], NULL, 0);
        else if (option == INF_ARG_ID) {
            int n = (int)strlen(argv[i]);
            if (ids->used + n + 2 < ids->capacity) {
                strcpy(ids->multi + ids->used, argv[i]);
                ids->used += n + 1;
                ids->multi[ids->used] = 0;
            }
        }
    }
    return 0;
}

static int infParse(int argc, char **argv, const char *drivers, IDLIST *ids, FILE *out)
{
    INFPRINT print;
    INFOPS ops = { NULL, infPrintCreate, infPrintSet, infPrintRemove, infPrintClose, infPrintSection,
                   NULL, infPrintNote, NULL };
    INFHELD held;
    unsigned long quirks = 0;
    print.out = out;
    print.failed = 0;
    ops.context = &print;
    if (infHoldArgs(argc, argv, drivers, &held, ids, &quirks)) return 1;
    infImportHeld(&held, &ops, NULL);
    infRelease(&held);
    if (print.failed) {
        fprintf(stderr, "Cannot print INF settings (out of memory)\n");
        return 1;
    }
    infPrintIds(out, ids);
    return 0;
}

#endif
