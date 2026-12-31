/* HOSTCTL's writing of no-clobber INF values into the host's templates:
 * which line of the held INFs is the effective one for a name, the marker
 * keys <part>.NoClobber beside Driver and Hardware, and the sweep of the
 * markers no line asks for any more (design record 0188, sections 3.1 and
 * 3.2). Included by hostctl_inf.h, whose reader it uses.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HOSTCTL_NOCLOBBER_H
#define HOSTCTL_NOCLOBBER_H

/* The flags word of an AddReg line, setupapi.h (Windows 2000 DDK). */
#define INF_FLAG_NOCLOBBER 0x00000002UL     /* FLG_ADDREG_NOCLOBBER */
#define INF_FLAG_DELVAL 0x00000004UL        /* FLG_ADDREG_DELVAL */
#define INF_FLAG_APPEND 0x00000008UL        /* FLG_ADDREG_APPEND */
#define INF_FLAG_KEYONLY 0x00000010UL       /* FLG_ADDREG_KEYONLY */
#define INF_FLAG_OVERWRITEONLY 0x00000020UL /* FLG_ADDREG_OVERWRITEONLY */

#define INF_NAME 256                        /* a field of the reader, the longest name an INF gives */
#define INF_MARKER_PATH 600                 /* a marker's subkey path during the sweep */
#ifndef INF_MODELS                          /* the test also runs with a few */
#define INF_MODELS 2048                     /* models, and lines of a part, that are looked up; */
#define INF_LINES 1024                      /* past this many the INFs are read through instead */
#endif
#define INF_TABLES 6
#define INF_LIST 64                         /* the sections one AddReg line names */

enum { INF_DRIVER, INF_HARDWARE, INF_PARTS };

static const char *const infPart[INF_PARTS] = { "Driver", "Hardware" };
static const char *const infPartMarkers[INF_PARTS] = { "Driver.NoClobber", "Hardware.NoClobber" };

/* The models of an INF, one install section and hardware ID at a time: f[0]
 * is the section, f[field] the ID, upper-cased as the host compares it. Only
 * the undecorated models section is read (the first field after '='): the
 * IDs of a decorated one stand for systems newer than the host's. */
typedef struct {
    const INFFILE *doc;
    size_t maker, model;                    /* the lines after those being read */
    int field, fields;
    char f[16][INF_NAME];
} INFMODEL;

static void infModelFirst(INFMODEL *w, const INFFILE *doc)
{
    w->doc = doc;
    w->maker = infSection(doc, "Manufacturer");
    w->model = INF_NO_SECTION;
    w->field = w->fields = 0;
}

static int infModelNext(INFMODEL *w)
{
    const INFFILE *doc = w->doc;
    for (;;) {
        char *p;
        while (++w->field < w->fields)
            if (w->f[w->field][0]) {
                for (p = w->f[w->field]; *p; ++p) *p = (char)toupper((unsigned char)*p);
                return 1;
            }
        w->field = w->fields = 0;
        if (w->model < doc->count && doc->line[w->model][0] != '[') {
            p = strchr(doc->line[w->model++], '=');
            if (p) w->fields = infFields(doc, p + 1, w->f, 16);
            continue;
        }
        if (w->maker >= doc->count || doc->line[w->maker][0] == '[') return 0;
        w->model = INF_NO_SECTION;
        p = strchr(doc->line[w->maker++], '=');
        if (!p) continue;
        infFields(doc, p + 1, w->f, 1);
        w->model = infSection(doc, w->f[0]);
    }
}

/* The HKR lines of the AddReg sections that the AddReg lines of an install
 * section name, every one of these lines in its order, as Windows 2000's
 * setup takes them, and each section's lines in theirs. Only the first "max"
 * fields are expanded: f[1] the subkey, f[2] the value name, f[3] the
 * flags, then the data, whose rest infFieldNext reads. */
typedef struct {
    const INFFILE *doc;
    char names[INF_LIST][INF_NAME], f[8][INF_NAME];
    int max, count, at, fields;
    size_t next;                            /* the install section's next line */
    const char *over;                       /* an AddReg line that names more than INF_LIST */
    size_t line;
    int number;                             /* the line's place among the list's HKR lines */
    unsigned long flags;
} INFLINES;

static unsigned long infLineFlags(char f[][INF_NAME], int fields)
{
    return fields > 3 && f[3][0] ? strtoul(f[3], NULL, 0) : 0;
}

/* Writes a subkey path as the registry keeps it: one backslash between two
 * components and none at the ends. A path with a byte above ASCII stays as
 * it is written: 5Ch can be the second byte of a character there, and such a
 * line is a plain one, whose key the registry makes as it always did. */
static void infPathNormal(char *path)
{
    char *in = path, *out = path;
    for (; *in; ++in) if (*in & 0x80) return;
    in = path;
    for (; *in; ++in)
        if (*in != '\\' || (out != path && in[1] && in[1] != '\\')) *out++ = *in;
    *out = 0;
}

/* The fields of a line. Its subkey is normal from here on, for comparing it
 * and for every key made from it. */
static int infLineRead(const INFFILE *doc, const char *line, char f[][INF_NAME], int max)
{
    int fields = infFields(doc, line, f, max);
    if (fields > 1) infPathNormal(f[1]);
    return fields;
}

static void infLinesFirst(INFLINES *l, const INFFILE *doc, size_t section, int max)
{
    l->doc = doc;
    l->max = max;
    l->next = section;
    l->over = NULL;
    l->count = 0;
    l->at = -1;
    l->line = INF_NO_SECTION;
    l->number = -1;
}

/* The names of the install section's next AddReg line; 0 for none. A string
 * of [Strings] can stand for several of them. */
static int infLinesList(INFLINES *l)
{
    static char key[INF_NAME], names[1024];
    const INFFILE *doc = l->doc;
    while (l->next < doc->count && doc->line[l->next][0] != '[') {
        const char *line = doc->line[l->next++], *eq = strchr(line, '=');
        if (!eq) continue;
        infExpand(doc, line, (int)(eq - line), key, sizeof(key));
        if (infIcmp(key, "AddReg")) continue;
        l->count = 0;
        for (++eq; infFieldNext(doc, &eq, names, sizeof(names));) {
            char *name = names, *end;
            for (; name; name = end ? end + 1 : NULL) {
                int n;
                if (l->count == INF_LIST) {
                    l->over = line;
                    eq = NULL;
                    break;
                }
                end = strchr(name, ',');
                while (*name == ' ' || *name == '\t') ++name;
                n = end ? (int)(end - name) : (int)strlen(name);
                while (n > 0 && (name[n - 1] == ' ' || name[n - 1] == '\t')) --n;
                if (n >= INF_NAME) n = INF_NAME - 1;
                memcpy(l->names[l->count], name, n);
                l->names[l->count++][n] = 0;
            }
        }
        l->at = 0;
        return 1;
    }
    return 0;
}

static int infLinesNext(INFLINES *l)
{
    const INFFILE *doc = l->doc;
    for (;;) {
        while (l->line >= doc->count || doc->line[l->line][0] == '[') {
            if (++l->at >= l->count && !infLinesList(l)) return 0;
            l->line = infSection(doc, l->names[l->at]);
        }
        l->fields = infLineRead(doc, doc->line[l->line++], l->f, l->max);
        if (l->fields < 3 || infIcmp(l->f[0], "HKR")) continue;
        l->flags = infLineFlags(l->f, l->fields);
        ++l->number;
        return 1;
    }
}

/* The lines of an install section's Driver or Hardware part; 0 for none. */
static int infPartLines(INFLINES *l, const INFFILE *doc, const char *install, int part, int max)
{
    static char section[300];
    size_t at = infInstall(doc, install, part == INF_HARDWARE ? ".HW" : "", section);
    if (at == INF_NO_SECTION) return 0;
    infLinesFirst(l, doc, at, max);
    return 1;
}

/* ------------------------------------------------------------ the names
 * Names are taken for one another only within printable ASCII without '?',
 * compared as the NT registry compares them in that range. HOSTCTL sees the
 * registry through its ANSI functions, where '?' also stands for a character
 * the conversion could not map. */
static int infFold(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int infPlainAscii(const char *name)
{
    for (; *name; ++name) if (*name < 0x20 || *name > 0x7e || *name == '?') return 0;
    return 1;
}

static int infSameName(const char *a, const char *b)
{
    for (; infFold((unsigned char)*a) == infFold((unsigned char)*b); ++a, ++b) if (!*a) return 1;
    return 0;
}

/* Hardware IDs that share an AddReg key: '\' is stored as '#'. */
static int infSameId(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        int x = *a == '\\' ? '#' : infFold((unsigned char)*a), y = *b == '\\' ? '#' : infFold((unsigned char)*b);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

static unsigned long infHash(unsigned long hash, int c)
{
    return ((hash ^ (unsigned long)c) * 16777619UL) & 0xffffffffUL;
}

static unsigned long infHashId(const char *id)
{
    unsigned long hash = 2166136261UL;
    for (; *id; ++id) hash = infHash(hash, *id == '\\' ? '#' : infFold((unsigned char)*id));
    return hash;
}

static unsigned long infHashValue(const char *path, const char *name)
{
    unsigned long hash = 2166136261UL;
    for (; *path; ++path) hash = infHash(hash, infFold((unsigned char)*path));
    hash = infHash(hash, 0x100);
    for (; *name; ++name) hash = infHash(hash, infFold((unsigned char)*name));
    return hash;
}

/* --------------------------------------------------- the effective line
 * For each AddReg key, part, subkey and value name the last model that has a
 * line for it decides, the INFs in argument order and their models in
 * theirs. Among the lines of one model's part, in the order of its lists,
 * infDecide picks as Windows 2000's setup does when it takes them one after
 * the other. Nothing is allocated. An xHCI INF gives 69 no-clobber lines
 * to each of 157 hardware IDs, so the models and the lines of the last few
 * sections used are kept as hashes with the line each came from, and only a
 * line whose hash fits is read again to be compared. */
typedef struct { unsigned long hash; const char *line; } INFROW;

typedef struct {
    const INFFILE *doc;
    char install[INF_NAME];
    int part, count;
    INFROW row[INF_LINES];
} INFTABLE;

typedef struct { unsigned long hash; const char *line; short inf, field; } INFVISITED;

typedef struct {
    const INFHELD *held;
    const INFFILE *doc;
    const INFOPS *ops;
    char *idPart;
    const char *install, *id;
    int visit, visits;                      /* this model's place among all of them */
    int values, kept, ids, function[2];
    const char *noted[32];                  /* lines already told of */
    int notes, nextTable;
    INFVISITED model[INF_MODELS];
    INFTABLE table[INF_TABLES];
} INFIMPORT;

typedef struct {
    int visit, number;                      /* number: the deciding line, -1 none */
    int first;                              /* where its list of strings begins, else the same line */
    unsigned long flags;
} INFLAST;

static int infIsList(unsigned long flags) { return (flags & 0x10001) == 0x10000; }

/* A line that adds its strings to the list an earlier line gave. */
static int infAppends(unsigned long flags)
{
    return infIsList(flags) && (flags & INF_FLAG_APPEND) && !(flags & (INF_FLAG_NOCLOBBER | INF_FLAG_KEYONLY | INF_FLAG_DELVAL));
}

/* The next line of a name: a line for the key alone gives no value; one that
 * does not overwrite, or only overwrites, asks whether there is a value. */
static void infDecide(INFLAST *last, int number, unsigned long flags)
{
    int value = last->number >= 0 && !(last->flags & INF_FLAG_DELVAL);
    if (flags & INF_FLAG_KEYONLY) return;
    if (!(flags & INF_FLAG_DELVAL) && (flags & (value ? INF_FLAG_NOCLOBBER : INF_FLAG_OVERWRITEONLY))) return;
    if (value && infAppends(flags) && infIsList(last->flags)) flags |= last->flags & INF_FLAG_NOCLOBBER;
    else last->first = number;
    last->number = number;
    last->flags = flags;
}

/* The deciding line among those a section's lists have for a name; 0 for none. */
static int infScanLines(const INFFILE *doc, size_t section, const char *path, const char *name, INFLAST *last)
{
    static INFLINES l;
    last->number = -1;
    infLinesFirst(&l, doc, section, 4);
    while (infLinesNext(&l))
        if (infSameName(l.f[1], path) && infSameName(l.f[2], name)) infDecide(last, l.number, l.flags);
    return last->number >= 0;
}

/* The lines of a part, NULL when there are too many for a table. */
static const INFTABLE *infTable(INFIMPORT *x, const INFFILE *doc, const char *install, int part)
{
    static INFLINES l;
    INFTABLE *t;
    int i;
    for (i = 0; i < INF_TABLES; ++i) {
        t = &x->table[i];
        if (t->doc == doc && t->part == part && !strcmp(t->install, install)) return t->count <= INF_LINES ? t : NULL;
    }
    t = &x->table[x->nextTable];
    x->nextTable = (x->nextTable + 1) % INF_TABLES;
    t->doc = doc;
    t->part = part;
    strcpy(t->install, install);
    t->count = 0;
    if (infPartLines(&l, doc, install, part, 4))
        for (; infLinesNext(&l); ++t->count)
            if (t->count < INF_LINES) {
                t->row[t->count].hash = infHashValue(l.f[1], l.f[2]);
                t->row[t->count].line = doc->line[l.line - 1];
            }
    return t->count <= INF_LINES ? t : NULL;
}

/* The deciding line of one model's part for the name; 0 for none. */
static int infScanModel(INFIMPORT *x, const INFFILE *doc, const char *install, int part,
                        const char *path, const char *name, INFLAST *last)
{
    static char f[4][INF_NAME], section[300];
    const INFTABLE *t = infTable(x, doc, install, part);
    int i;
    if (t) {
        unsigned long hash = infHashValue(path, name);
        last->number = -1;
        for (i = 0; i < t->count; ++i) {
            unsigned long flags;
            if (t->row[i].hash != hash) continue;
            flags = infLineFlags(f, infLineRead(doc, t->row[i].line, f, 4));
            if (infSameName(f[1], path) && infSameName(f[2], name)) infDecide(last, i, flags);
        }
        return last->number >= 0;
    }
    return infScanLines(doc, infInstall(doc, install, part == INF_HARDWARE ? ".HW" : "", section), path, name, last);
}

/* The last model from "at" back that has this one's key: its place, with
 * its section, or -1. Only for models within the table. */
static int infSameModel(INFIMPORT *x, int at, const INFFILE **doc, const char **install)
{
    static char f[16][INF_NAME];
    for (; at >= 0; --at) {
        const INFVISITED *m = &x->model[at];
        if (m->hash != x->model[x->visit].hash) continue;
        *doc = x->doc;
        *install = x->install;
        if (at == x->visit) return at;
        *doc = &x->held->inf[m->inf].doc;
        *install = f[0];
        infFields(*doc, strchr(m->line, '=') + 1, f, m->field + 1);
        if (infSameId(f[m->field], x->id)) return at;
    }
    return -1;
}

/* The effective line of a name of this model's key; last->visit is -1 when
 * no held INF names it. */
static void infScan(INFIMPORT *x, int part, const char *path, const char *name, INFLAST *last)
{
    static INFMODEL w;
    const INFFILE *doc;
    const char *install;
    INFLAST found;
    int i, visit;
    last->visit = -1;
    if (x->visits <= INF_MODELS) {
        for (visit = x->visits - 1; (visit = infSameModel(x, visit, &doc, &install)) >= 0; --visit)
            if (infScanModel(x, doc, install, part, path, name, last)) {
                last->visit = visit;
                return;
            }
        return;
    }
    for (visit = i = 0; i < x->held->count; ++i)
        for (infModelFirst(&w, &x->held->inf[i].doc); infModelNext(&w); ++visit)
            if (infSameId(w.f[w.field], x->id) && infScanModel(x, w.doc, w.f[0], part, path, name, &found)) {
                *last = found;
                last->visit = visit;
            }
}

/* Whether a line decides its name's value; what it decides is in last. */
static int infEffective(INFIMPORT *x, int part, const INFLINES *at, INFLAST *last)
{
    infScan(x, part, at->f[1], at->f[2], last);
    return last->visit == x->visit && last->number == at->number;
}

/* Whether a later model has this one's key. */
static int infLaterModel(INFIMPORT *x)
{
    static INFMODEL w;
    const INFFILE *doc;
    const char *install;
    int i, visit = 0, last = x->visit;
    if (x->visits <= INF_MODELS) return infSameModel(x, x->visits - 1, &doc, &install) != x->visit;
    for (i = 0; i < x->held->count; ++i)
        for (infModelFirst(&w, &x->held->inf[i].doc); infModelNext(&w); ++visit)
            if (infSameId(w.f[w.field], x->id)) last = visit;
    return last != x->visit;
}

/* Notes every model before the first phase. */
static void infPlan(INFIMPORT *x)
{
    static INFMODEL w;
    int i;
    for (i = 0; i < x->held->count; ++i)
        for (infModelFirst(&w, &x->held->inf[i].doc); infModelNext(&w); ++x->visits)
            if (x->visits < INF_MODELS) {
                INFVISITED *m = &x->model[x->visits];
                m->hash = infHashId(w.f[w.field]);
                m->line = w.doc->line[w.model - 1];
                m->inf = (short)i;
                m->field = (short)w.field;
            }
}

/* Sets the model the import is at. */
static void infVisit(INFIMPORT *x, const INFMODEL *w)
{
    char *p;
    x->doc = w->doc;
    x->install = w->f[0];
    x->id = w->f[w->field];
    strcpy(x->idPart, x->id);
    for (p = x->idPart; *p; ++p) if (*p == '\\') *p = '#';
}

/* ------------------------------------------------------------- messages */
static int infFailures(const INFOPS *ops)
{
    return ops->failures ? ops->failures(ops->context) : 0;
}

static char infMessage[2048];

static void infTell(const INFOPS *ops)
{
    if (ops->note) ops->note(ops->context, infMessage);
}

/* A name as it can be printed: other bytes as \xNN. */
static char *infShown(const char *name, char *out)
{
    char *p = out;
    for (; *name; ++name) {
        if (*name < 0x20 || *name > 0x7e) p += sprintf(p, "\\x%02X", (unsigned)(unsigned char)*name);
        else *p++ = *name;
    }
    *p = 0;
    return out;
}

/* ----------------------------------------- phase A: the markers first */
static int infMarks(unsigned long flags)
{
    return (flags & INF_FLAG_NOCLOBBER) && !(flags & INF_FLAG_DELVAL);
}

/* What a line lacks is told of once, not once for each of the hardware IDs
 * that share its section; 0 when it was. */
static int infNotNoted(INFIMPORT *x, const char *line)
{
    int i;
    for (i = 0; i < x->notes; ++i) if (x->noted[i] == line) return 0;
    if (x->notes < (int)(sizeof(x->noted) / sizeof(x->noted[0]))) x->noted[x->notes++] = line;
    return 1;
}

static void infNotMarked(INFIMPORT *x, const INFLINES *l)
{
    static char key[4 * INF_NAME], name[4 * INF_NAME];
    if (!infNotNoted(x, l->doc->line[l->line - 1])) return;
    sprintf(infMessage, "INF settings: value \"%.700s\" of subkey \"%.700s\" is written without its no-clobber flag: "
            "its name has a character that is not printable ASCII, or a question mark",
            infShown(l->f[2], name), infShown(l->f[1], key));
    infTell(x->ops);
}

static void infMarkModel(INFIMPORT *x)
{
    static INFLINES l;
    const INFOPS *ops = x->ops;
    void *id = NULL;
    int part;
    for (part = 0; part < INF_PARTS; ++part) {
        void *markers = NULL, *key;
        if (!infPartLines(&l, x->doc, x->install, part, 4)) continue;
        while (infLinesNext(&l)) {
            INFLAST last;
            if (!infEffective(x, part, &l, &last) || !infMarks(last.flags)) continue;
            if (!infPlainAscii(l.f[1]) || !infPlainAscii(l.f[2])) { infNotMarked(x, &l); continue; }
            if (!id && !(id = ops->create(ops->context, NULL, x->held->idPath))) continue;
            if (!markers && !(markers = ops->create(ops->context, id, infPartMarkers[part]))) continue;
            if (!l.f[1][0]) key = markers;
            else if (!(key = ops->create(ops->context, markers, l.f[1]))) continue;
            infDword(ops, key, l.f[2], 1);
            if (key != markers) ops->close(ops->context, key);
        }
        if (markers) ops->close(ops->context, markers);
    }
    if (id) ops->close(ops->context, id);
}

/* ---------------------------------- phase C: the stale markers after all */
enum { INF_IN_SET, INF_OUTSIDE, INF_AMBIGUOUS, INF_UNREAD };

typedef struct {
    INFIMPORT *x;
    int part;
    int outside, ambiguous, unread, told;
    char path[INF_MARKER_PATH];
} INFSWEEP;

static int infMarkerEntry(const INFOPS *ops, int keys, void *key, int index, char *name)
{
    return (keys ? ops->markers->key : ops->markers->value)(ops->context, key, index, name, INF_NAME);
}

/* The hashes of a key's entries as they are seen, so that one is compared
 * with the others only when two of them fit; count is past INF_LINES when
 * there are too many. */
typedef struct { int count; unsigned long hash[INF_LINES]; } INFSEEN;

static void infMarkersSeen(const INFOPS *ops, int keys, void *key, INFSEEN *seen)
{
    static char name[INF_NAME];
    int result;
    for (seen->count = 0; seen->count <= INF_LINES; ++seen->count) {
        result = infMarkerEntry(ops, keys, key, seen->count, name);
        if (result == INF_ENTRY_NONE || result == INF_ENTRY_FAILED) return;     /* met again by the sweep */
        if (seen->count < INF_LINES) seen->hash[seen->count] = result == INF_ENTRY_READ ? infHashValue("", name) : 0;
    }
}

static void infMarkerGone(INFSEEN *seen, int index)
{
    if (seen->count > INF_LINES) return;
    for (--seen->count; index < seen->count; ++index) seen->hash[index] = seen->hash[index + 1];
}

/* Whether the entry at index, seen as name, is one HOSTCTL can tell: another
 * entry of the same folded name may be the one meant, and a name the entry
 * is not found by is the ANSI form of another. */
static int infMarkerKind(const INFOPS *ops, int keys, void *key, int index, const char *name, const INFSEEN *seen)
{
    static char other[INF_NAME];
    int i, result;
    if (!infPlainAscii(name)) return INF_OUTSIDE;
    if (seen && seen->count > INF_LINES) seen = NULL;
    for (i = 0; seen && i < seen->count && (i == index || seen->hash[i] != seen->hash[index]); ++i) ;
    if (!seen || i < seen->count)
        for (i = 0; (result = infMarkerEntry(ops, keys, key, i, other)) != INF_ENTRY_NONE; ++i) {
            if (result == INF_ENTRY_FAILED) return INF_UNREAD;
            if (i != index && result == INF_ENTRY_READ && infSameName(other, name)) return INF_AMBIGUOUS;
        }
    result = ops->markers->holds(ops->context, key, name, keys);
    return result > 0 ? INF_IN_SET : result ? INF_UNREAD : INF_OUTSIDE;
}

static void infMarkerStays(INFSWEEP *s, const char *name)
{
    if (s->told) return;
    s->told = 1;
    sprintf(infMessage, "INF settings: the stale marker %.400s\\%s%s%.600s\\%.255s could not be removed; run the install again",
            s->x->held->idPath, infPartMarkers[s->part], s->path[0] ? "\\" : "", s->path, name);
    infTell(s->x->ops);
}

/* The values of a marker key; the number left. */
static int infSweepValues(INFSWEEP *s, void *key)
{
    static char name[INF_NAME];
    static INFSEEN seen;
    const INFOPS *ops = s->x->ops;
    int index = 0, result;
    infMarkersSeen(ops, 0, key, &seen);
    while ((result = infMarkerEntry(ops, 0, key, index, name)) != INF_ENTRY_NONE) {
        int before = infFailures(ops), kind;
        if (result == INF_ENTRY_FAILED) { s->unread = 1; return 1; }
        kind = result == INF_ENTRY_LONG ? INF_OUTSIDE : infMarkerKind(ops, 0, key, index, name, &seen);
        if (kind == INF_IN_SET) {
            INFLAST last;
            infScan(s->x, s->part, s->path, name, &last);
            if (last.visit < 0 || !infMarks(last.flags)) {
                ops->remove(ops->context, key, name);
                if (infFailures(ops) == before) { infMarkerGone(&seen, index); continue; }
                infMarkerStays(s, name);
            }
        }
        if (kind == INF_OUTSIDE) s->outside = 1;
        if (kind == INF_AMBIGUOUS) s->ambiguous = 1;
        if (kind == INF_UNREAD) s->unread = 1;
        ++index;
    }
    return index;
}

/* A marker key and those below it; returns whether it is left empty. */
static int infSweepKey(INFSWEEP *s, void *key)
{
    static char name[INF_NAME];
    const INFOPS *ops = s->x->ops;
    size_t length = strlen(s->path);
    int left = infSweepValues(s, key), index = 0, result;
    while ((result = infMarkerEntry(ops, 1, key, index, name)) != INF_ENTRY_NONE) {
        int before = infFailures(ops), kind;
        void *child;
        if (result == INF_ENTRY_FAILED) { s->unread = 1; return 0; }
        kind = result == INF_ENTRY_LONG ? INF_OUTSIDE : infMarkerKind(ops, 1, key, index, name, NULL);
        if (kind == INF_IN_SET && length + strlen(name) + 2 > sizeof(s->path)) kind = INF_OUTSIDE;
        if (kind == INF_IN_SET && !(child = ops->markers->open(ops->context, key, name))) kind = INF_UNREAD;
        if (kind == INF_IN_SET) {
            char *own = s->path + length;
            int empty;
            if (length) *own++ = '\\';
            strcpy(own, name);
            empty = infSweepKey(s, child);
            ops->close(ops->context, child);
            strcpy(name, own);              /* the keys below used the buffer */
            s->path[length] = 0;
            if (empty) {
                ops->markers->removeKey(ops->context, key, name);
                if (infFailures(ops) == before) continue;
                infMarkerStays(s, name);
            }
        }
        if (kind == INF_OUTSIDE) s->outside = 1;
        if (kind == INF_AMBIGUOUS) s->ambiguous = 1;
        if (kind == INF_UNREAD) s->unread = 1;
        ++index;
    }
    return !left && !index;
}

/* Sweeps the marker keys of this model's AddReg key. Returns 1 when a
 * marker that should go is left. */
static int infSweepModel(INFIMPORT *x)
{
    static INFSWEEP s;
    const INFOPS *ops = x->ops;
    int before = infFailures(ops);
    void *id = ops->markers->open(ops->context, NULL, x->held->idPath);
    memset(&s, 0, sizeof(s));
    s.x = x;
    if (!id) s.unread = 1;
    for (s.part = 0; id && s.part < INF_PARTS; ++s.part) {
        void *key = ops->markers->open(ops->context, id, infPartMarkers[s.part]);
        int empty;
        if (!key) continue;
        s.path[0] = 0;
        empty = infSweepKey(&s, key);
        ops->close(ops->context, key);
        if (empty) ops->markers->removeKey(ops->context, id, infPartMarkers[s.part]);
    }
    if (id) ops->close(ops->context, id);
    if (s.outside) {
        sprintf(infMessage, "INF settings: a marker whose name is not printable ASCII is left under %.900s", x->held->idPath);
        infTell(ops);
    }
    if (s.ambiguous) {
        sprintf(infMessage, "INF settings: ambiguous marker names under %.900s; remove the marker key by hand and run the install again",
                x->held->idPath);
        infTell(ops);
    }
    if (!s.told && (s.unread || infFailures(ops) != before)) {
        sprintf(infMessage, "INF settings: the markers under %.900s could not all be read or removed; run the install again",
                x->held->idPath);
        infTell(ops);
    }
    return s.ambiguous || s.unread || infFailures(ops) != before;
}

#endif
