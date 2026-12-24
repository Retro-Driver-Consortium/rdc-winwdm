/* See drvlogic.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../include/wkdrvset.h"
#ifdef WK_DRIVER_SETUP
#include <string.h>
#include "drvlogic.h"
#include "drvtext.h"

#define NO_SUCH_DEVICE 0xC000000EUL

static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int sameN(const char *a, const char *b, size_t n)
{
    for (; n; --n, ++a, ++b) if (upper((unsigned char)*a) != upper((unsigned char)*b)) return 0;
    return 1;
}

int WkDrvAdd(char *out, size_t capacity, const char *text, const char *name)
{
    size_t used = strlen(out), n;
    for (; *text; ++text) {
        const char *put = text;
        n = 1;
        if (*text == '|') { put = name ? name : ""; n = strlen(put); }
        if (used + n >= capacity) return 0;
        memcpy(out + used, put, n);
        used += n;
        out[used] = 0;
    }
    return 1;
}

int WkDrvArgument(char *out, size_t capacity, const char *text)
{
    size_t n = strlen(text), used = strlen(out);
    /* A quote cannot be passed on, and a backslash before the last one would hide it. */
    if (strchr(text, '"') || (n && text[n - 1] == '\\') || used + n + 4 > capacity) return 0;
    if (used) out[used++] = ' ';
    out[used++] = '"';
    memcpy(out + used, text, n);
    strcpy(out + used + n, "\"");
    return 1;
}

/* The next line of *TEXT, without its end; its length, or -1 after the last. */
static long nextLine(const char **text, const char **line)
{
    const char *p = *text;
    size_t n;
    while (*p == '\r' || *p == '\n') ++p;
    if (!*p) return -1;
    for (n = 0; p[n] && p[n] != '\r' && p[n] != '\n'; ++n) ;
    *line = p;
    *text = p + n;
    return (long)n;
}

/* Names with commas; one that does not fit is left out. */
static void more(char *list, size_t capacity, const char *name, size_t n)
{
    size_t used = strlen(list);
    if (used + n + 3 > capacity) return;
    if (used) { strcpy(list + used, ", "); used += 2; }
    memcpy(list + used, name, n);
    list[used + n] = 0;
}

/* The value of LINE when its name is WORD. */
static const char *named(const char *line, long n, const char *word, size_t *size)
{
    size_t w = strlen(word);
    if ((size_t)n < w + 1 || memcmp(line, word, w) || line[w] != '=') return NULL;
    *size = (size_t)n - w - 1;
    return line + w + 1;
}

static int take(char *out, size_t capacity, const char *from, size_t n)
{
    if (n >= capacity) return 0;
    memcpy(out, from, n);
    out[n] = 0;
    return 1;
}

/* Field I of a model line, its fields separated by tabs. */
static const char *field(const char *value, size_t size, int i, size_t *n)
{
    const char *end = value + size, *tab;
    for (;; --i) {
        tab = memchr(value, '\t', (size_t)(end - value));
        if (!i) {
            *n = (size_t)((tab ? tab : end) - value);
            return value;
        }
        if (!tab) return NULL;
        value = tab + 1;
    }
}
enum { MODEL_SERVICE, MODEL_FILE, MODEL_INF, MODEL_KEY, MODEL_ID, MODEL_TITLE };

/* 1 when the model line is one of driver I. */
static int driverOf(const WkPlanDriver *d, const char *value, size_t size)
{
    size_t a, b, c;
    const char *service = field(value, size, MODEL_SERVICE, &a), *file = field(value, size, MODEL_FILE, &b),
               *inf = field(value, size, MODEL_INF, &c);
    return service && file && inf && a == strlen(d->service) && sameN(service, d->service, a) &&
           b == strlen(d->file) && sameN(file, d->file, b) && c == strlen(d->inf) && sameN(inf, d->inf, c);
}

int WkPlanRead(WkPlan *plan, const char *text, const char *target)
{
    const char *line, *value;
    size_t size, n;
    long length;
    unsigned i;
    int form = 0, right = 0;
    memset(plan, 0, sizeof(*plan));
    plan->text = text;
    while ((length = nextLine(&text, &line)) >= 0) {
        if ((value = named(line, length, "plan", &size)) != NULL) form = size == 1 && *value == '1';
        else if ((value = named(line, length, "target", &size)) != NULL) right = size == strlen(target) && sameN(value, target, size);
        else if ((value = named(line, length, "needs", &size)) != NULL) {
            if (size == 4 && sameN(value, "kmdf", 4)) plan->kmdf = 1;
            if (size == 3 && sameN(value, "net", 3)) plan->net = 1;
        } else if ((value = named(line, length, "missing", &size)) != NULL) more(plan->missing, sizeof(plan->missing), value, size);
        else if ((value = named(line, length, "model", &size)) != NULL) {
            WkPlanDriver *d;
            const char *f;
            f = field(value, size, MODEL_SERVICE, &n);
            if (!f || !n) { ++plan->bare; continue; }
            for (i = 0; i < plan->count; ++i) if (driverOf(&plan->driver[i], value, size)) break;
            if (i < plan->count) {
                d = &plan->driver[i];
                ++d->models;
                f = field(value, size, MODEL_TITLE, &n);
                if (f && (n != d->titleSize || memcmp(f, d->fullTitle, n))) d->mixed = 1;
                continue;
            }
            if (plan->count == WK_PLAN_DRIVERS) { plan->more = 1; continue; }
            d = &plan->driver[plan->count];
            if (!take(d->service, sizeof(d->service), f, n) ||
                (f = field(value, size, MODEL_FILE, &n)) == NULL || !take(d->file, sizeof(d->file), f, n) ||
                (f = field(value, size, MODEL_INF, &n)) == NULL || !take(d->inf, sizeof(d->inf), f, n) ||
                (f = field(value, size, MODEL_TITLE, &n)) == NULL) { plan->more = 1; continue; }
            d->fullTitle = f;
            d->titleSize = n;
            if (n >= sizeof(d->title)) n = sizeof(d->title) - 1;
            take(d->title, sizeof(d->title), f, n);
            d->models = 1;
            ++plan->count;
        }
    }
    return form && right;
}

const char *WkPlanTarget(unsigned long version)
{
    unsigned major = (unsigned)(version & 0xff), minor = (unsigned)(version >> 8 & 0xff);
    if (version & 0x80000000UL) return "";
    if (major == 3) return minor < 50 ? "nt31-x86" : minor < 51 ? "nt35-x86" : "nt351-x86";
    return major == 4 ? "nt4-x86" : "";
}

int WkPlanModels(char *out, size_t capacity, const WkPlan *plan, unsigned i)
{
    const char *text = plan->text, *line, *value, *key;
    char argument[600];
    size_t size, n;
    long length;
    int any = 0;
    while ((length = nextLine(&text, &line)) >= 0) {
        value = named(line, length, "model", &size);
        if (!value || !driverOf(&plan->driver[i], value, size)) continue;
        key = field(value, size, MODEL_KEY, &n);
        if (!key || n + 8 > sizeof(argument)) return 0;
        strcpy(argument, "/model:");
        memcpy(argument + 7, key, n);
        argument[7 + n] = 0;
        if (!WkDrvArgument(out, capacity, argument)) return 0;
        any = 1;
    }
    return any;
}

/* The longest ID of driver I that is in TREE, 0 for none; TITLE, where it is
 * not NULL, gets that model's name. */
static size_t present(const WkPlan *plan, unsigned i, const char *tree, char *title, size_t capacity)
{
    const char *text = plan->text, *line, *value, *id, *name, *p;
    size_t size, n, length, best = 0;
    long chars;
    while ((chars = nextLine(&text, &line)) >= 0) {
        value = named(line, chars, "model", &size);
        if (!value || !driverOf(&plan->driver[i], value, size)) continue;
        id = field(value, size, MODEL_ID, &n);
        if (!id || n <= best) continue;
        /* The tree has the whole ID, the INF often its first part. */
        for (p = tree; *p; ++p) {
            if (strlen(p) < n) break;
            if (upper((unsigned char)*p) != upper((unsigned char)*id) || !sameN(p, id, n)) continue;
            best = n;
            name = title ? field(value, size, MODEL_TITLE, &length) : NULL;
            if (name) take(title, capacity, name, length < capacity ? length : capacity - 1);
            break;
        }
    }
    return best;
}

int WkPlanPresent(const WkPlan *plan, unsigned i, const char *tree) { return present(plan, i, tree, NULL, 0) != 0; }

void WkPlanTitles(WkPlan *plan, const char *tree)
{
    unsigned i;
    for (i = 0; i < plan->count; ++i) {
        WkPlanDriver *d = &plan->driver[i];
        if (!d->mixed) continue;
        *d->title = 0;
        present(plan, i, tree, d->title, sizeof(d->title));
    }
}

/* ---------------------------------------------------------- HOSTCTL's answer */

void WkResultRead(WkDrvResult *r, const char *text)
{
    const char *line, *value;
    size_t size;
    long length;
    memset(r, 0, sizeof(*r));
    while ((length = nextLine(&text, &line)) >= 0) {
        if ((value = named(line, length, "outcome", &size)) != NULL) take(r->outcome, sizeof(r->outcome), value, size);
        else if ((value = named(line, length, "reason", &size)) != NULL) take(r->reason, sizeof(r->reason), value, size);
        else if ((value = named(line, length, "state", &size)) != NULL) take(r->state, sizeof(r->state), value, size);
        else if ((value = named(line, length, "sound", &size)) != NULL) take(r->sound, sizeof(r->sound), value, size);
        else if ((value = named(line, length, "name", &size)) != NULL) take(r->name, sizeof(r->name), value, size);
        else if ((value = named(line, length, "other", &size)) != NULL) take(r->other, sizeof(r->other), value, size);
        else if ((value = named(line, length, "error", &size)) != NULL) take(r->error, sizeof(r->error), value, size);
        else if ((value = named(line, length, "kept", &size)) != NULL) more(r->kept, sizeof(r->kept), value, size);
        else if ((value = named(line, length, "left", &size)) != NULL) more(r->left, sizeof(r->left), value, size);
        else if ((value = named(line, length, "missing", &size)) != NULL) {
            size_t used = strlen(r->missing);
            if (used + size + 2 > sizeof(r->missing)) continue;
            memcpy(r->missing + used, value, size);
            r->missing[used + size] = '\n';
        }
    }
}

void WkReasonText(char *out, size_t capacity, const WkDrvResult *r)
{
    static const struct { const char *word, *text; int error; } reasons[] = {
        {"rights", WKT_WHY_RIGHTS, 0}, {"setup", WKT_WHY_SETUP, 0}, {"busy", WKT_WHY_BUSY, 0},
        {"inf", WKT_WHY_NO_DRIVER, 0}, {"missing", WKT_WHY_MISSING, 0}, {"installed", WKT_WHY_INSTALLED, 0},
        {"version", WKT_WHY_VERSION, 0}, {"restart", WKT_WHY_RESTART, 0}, {"file", WKT_WHY_FILE, 0},
        {"files", WKT_WHY_FILES, 0}, {"usb", WKT_WHY_USB, 0}, {"hostoff", WKT_WHY_HOST_OFF, 0},
        {"hostother", WKT_WHY_HOST_OTHER, 0}, {"host", WKT_WHY_HOST, 1}, {"copy", WKT_WHY_COPY, 0},
        {"sound", WKT_WHY_SOUND, 0}, {"write", WKT_WHY_WRITE, 1}, {"left", WKT_LEFT, 0}, {"none", WKT_WHY_GONE, 0},
        {"convert", WKT_WHY_CONVERT, 0}, {"cabinet", WKT_WHY_CABINET, 0}, {"notool", WKT_WHY_NO_TOOL, 0},
        {"nostart", WKT_WHY_NO_START, 1}
    };
    size_t i;
    for (i = 0; i < sizeof(reasons) / sizeof(reasons[0]); ++i)
        if (!strcmp(r->reason, reasons[i].word)) {
            const char *name = reasons[i].error ? (*r->error ? r->error : "0") : !strcmp(r->reason, "left") ? r->left : r->name;
            WkDrvAdd(out, capacity, reasons[i].text, name);
            return;
        }
    WkDrvAdd(out, capacity, WKT_WHY_OTHER, r->reason);
}

void WkResultCheck(WkDrvResult *r, unsigned long code)
{
    unsigned long told = !strcmp(r->outcome, "done") ? 0 : !strcmp(r->outcome, "refused") ? 2 : 1;
    if (*r->outcome && told != (code == 3 ? 0 : code)) memset(r, 0, sizeof(*r));
}

/* took: the person let the new sound driver take NT 3.1's one entry; -1 not. */
void WkInstallText(char *out, size_t capacity, const WkDrvResult *r, int took)
{
    char why[600] = "";
    const char *name, *end;
    int shown = 0;
    *out = 0;
    if (!strcmp(r->outcome, "done")) {
        int running = !strcmp(r->state, "running");
        if (!strcmp(r->sound, "failed")) WkDrvAdd(out, capacity, WKT_SOUND_FAILED, NULL);
        else WkDrvAdd(out, capacity, running ? *r->sound && took >= 0 ? WKT_DONE_SOUND : WKT_DONE_RUNNING :
                 !strcmp(r->state, "nodevice") ? WKT_DONE_NO_DEVICE :
                 !strcmp(r->state, "notstarted") ? WKT_DONE_NOT_STARTED : WKT_DONE_RESTART, *r->error ? r->error : "0");
        if (took < 0) {
            WkDrvAdd(out, capacity, "\r\n", NULL);
            WkDrvAdd(out, capacity, WKT_OTHER_KEPT, NULL);
        }
        for (name = r->missing; shown < 10 && (end = strchr(name, '\n')) != NULL; name = end + 1, ++shown) {
            char file[WK_HOSTED_PATH];
            if (!take(file, sizeof(file), name, (size_t)(end - name))) continue;
            WkDrvAdd(out, capacity, "\r\n", NULL);
            WkDrvAdd(out, capacity, WKT_WHY_MISSING, file);
        }
        return;
    }
    if (!*r->outcome) { WkDrvAdd(out, capacity, WKT_NO_ANSWER, NULL); return; }
    /* A write that failed: not even "turned off" is known. */
    if (!strcmp(r->outcome, "unknown") || (!strcmp(r->outcome, "unfinished") && !strcmp(r->reason, "write"))) {
        WkDrvAdd(out, capacity, WKT_NOT_SAVED, NULL);
        return;
    }
    WkReasonText(why, sizeof(why), r);
    WkDrvAdd(out, capacity, !strcmp(r->outcome, "unfinished") ? WKT_NOT_FINISHED : WKT_NOT_INSTALLED, why);
}

void WkUninstallText(char *out, size_t capacity, const WkDrvResult *r)
{
    static char why[3000];
    *why = 0;
    *out = 0;
    if (!strcmp(r->outcome, "done")) {
        WkDrvAdd(out, capacity, !strcmp(r->state, "restart") ? WKT_GONE_RESTART : WKT_GONE, NULL);
    } else if (!*r->outcome) WkDrvAdd(out, capacity, WKT_NO_ANSWER, NULL);
    else if (strcmp(r->outcome, "refused") && !strcmp(r->reason, "write")) WkDrvAdd(out, capacity, WKT_UNINSTALL_NOT_SAVED, NULL);
    else {
        WkReasonText(why, sizeof(why), r);
        WkDrvAdd(out, capacity, !strcmp(r->outcome, "refused") ? WKT_NOT_UNINSTALLED : WKT_UNINSTALL_UNFINISHED, why);
    }
    if (*r->kept) {
        WkDrvAdd(out, capacity, "\r\n", NULL);
        WkDrvAdd(out, capacity, WKT_KEPT, r->kept);
    }
    if (*r->left && strcmp(r->reason, "left")) {
        WkDrvAdd(out, capacity, "\r\n", NULL);
        WkDrvAdd(out, capacity, WKT_LEFT, r->left);
    }
}

const char *WkDriverState(const WkHostedRow *row, int recorded, int running)
{
    if (!row) return WKT_UNFINISHED;
    if (row->disabled) return recorded ? WKT_UNFINISHED : WKT_OFF;
    if (row->imageFile == 2) return WKT_NO_FILE;
    if (!running || !row->hasStatus) return WKT_RESTART;
    if (!row->status) return WKT_RUNNING;
    return row->status == NO_SUCH_DEVICE ? WKT_NO_DEVICE : WKT_FAILED;
}

/* The details keep four lines, or two where large fonts leave less. */
void WkListRows(WkDrvRows *rows, int top, int bottom, int row)
{
    int gap = (row + 1) / 2, lines;
    rows->buttonHeight = row + 10;
    rows->buttonTop = bottom - gap - rows->buttonHeight;
    rows->listTop = top;
    lines = (rows->buttonTop - gap - top - gap - 8) / row;
    rows->listHeight = (lines >= 9 ? lines - 4 : lines - 2) * row + 4;
    if (rows->listHeight < row + 4) rows->listHeight = row + 4;
    rows->detailsTop = top + rows->listHeight + gap;
    rows->detailsHeight = rows->buttonTop - gap - rows->detailsTop;
    if (rows->detailsHeight < 0) rows->detailsHeight = 0;
}

void WkPlanRows(WkDrvRows *rows, int top, int bottom, int row, int several)
{
    int gap = (row + 1) / 2;
    memset(rows, 0, sizeof(*rows));
    if (several) {
        rows->listTop = top;
        /* The warnings below matter more than a third line of the choice. */
        rows->listHeight = row * (bottom - top >= row * 11 ? 3 : 2) + 4;
        top += rows->listHeight + gap;
    }
    rows->detailsTop = top;
    rows->detailsHeight = bottom - gap - top > 0 ? bottom - gap - top : 0;
}

static int below(char *out, size_t capacity, const char *folder, const char *name)
{
    size_t n = strlen(folder);
    *out = 0;
    if (!WkDrvAdd(out, capacity, folder, NULL) || (n && folder[n - 1] != '\\' && !WkDrvAdd(out, capacity, "\\", NULL)) ||
        !WkDrvAdd(out, capacity, name, NULL)) return 0;
    for (; *out; ++out) if (*out == '/') *out = '\\';
    return 1;
}

const char *WkInstallCommand(char *out, size_t capacity, const char *hostctl, const char *folder, const WkPlanDriver *d,
                             const char *result)
{
    char file[WK_HOSTED_PATH], inf[WK_HOSTED_PATH], title[128], *p;
    size_t n;
    if (d->file[0] == '*') return "cabinet";
    if (!*d->file) return "missing";
    strcpy(title, *d->title ? d->title : d->service);
    for (p = title; *p; ++p) if (*p == '"') *p = '\'';
    for (n = strlen(title); n && title[n - 1] == '\\'; --n) title[n - 1] = 0;
    *out = 0;
    if (!below(file, sizeof(file), folder, d->file) || !below(inf, sizeof(inf), folder, d->inf) ||
        !WkDrvArgument(out, capacity, hostctl) || !WkDrvAdd(out, capacity, " install", NULL) ||
        !WkDrvArgument(out, capacity, d->service) || !WkDrvArgument(out, capacity, file) ||
        !WkDrvAdd(out, capacity, " /inf", NULL) || !WkDrvArgument(out, capacity, inf) ||
        !WkDrvAdd(out, capacity, " /record /title", NULL) || !WkDrvArgument(out, capacity, title) ||
        !WkDrvAdd(out, capacity, " /result", NULL) || !WkDrvArgument(out, capacity, result)) return "files";
    return NULL;
}

int WkPlanWhole(const WkPlan *plan) { return plan->count == 1 && !plan->bare && !plan->more; }

static const char *leafOf(const char *path)
{
    const char *leaf = path;
    for (; *path; ++path) if (*path == '/' || *path == '\\') leaf = path + 1;
    return leaf;
}

int WkPlanIsOnly(const WkPlan *plan, const WkPlanDriver *wanted)
{
    const WkPlanDriver *d = &plan->driver[0];
    const char *a = leafOf(d->file), *b = leafOf(wanted->file);
    return WkPlanWhole(plan) && d->models == wanted->models && strlen(d->service) == strlen(wanted->service) &&
           sameN(d->service, wanted->service, strlen(d->service)) && strlen(d->inf) == strlen(wanted->inf) &&
           sameN(d->inf, wanted->inf, strlen(d->inf)) && strlen(a) == strlen(b) && sameN(a, b, strlen(a));
}
#endif
