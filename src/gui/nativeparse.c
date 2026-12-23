/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "nativeparse.h"
#include <string.h>

enum { HEADER, EVENTS, SNAPSHOT };
enum { SUMMARY, COMPONENT, KMDF, LOG, ADOPTION, DRIVER, OMISSION };

typedef struct {
    const char *source;
    const char *fields; /* Space-delimited whole field names. */
    unsigned section, kind;
} KeyRule;

#define IMAGE "File Version Sha256 Status"
#define RING "Event.# Generation Retained Lost Count Omitted Status"
#define ADOPT IMAGE " Stub.File Stub.Version Stub.Sha256 Stub.Status Binding Kmdf Framework"
static const KeyRule rules[] = {
    {"", "CollectorVersion SystemVersion", HEADER, SUMMARY},
    {"WdmKit.Control", "WdmMaxLevel WdmApproximate Status", SNAPSHOT, SUMMARY},
    {"SYSTEM.INI", "WdmMaxLevel WdmApproximate Status", SNAPSHOT, SUMMARY},
    {"WdmKit", "Wdm120Supplement Wdm600Files Status", SNAPSHOT, COMPONENT},
    {"KMDF", "KitVersion Ownership Route PendingRoute Boot.Decision Boot.Route Legacy Status", SNAPSHOT, KMDF},
    {"KMDF.Configured", "Framework Status", SNAPSHOT, KMDF},
    {"KMDF.Boot", "Framework Status", SNAPSHOT, KMDF},
    {"KMDF.Configured.Loader", IMAGE, SNAPSHOT, KMDF},
    {"KMDF.Configured.Library", IMAGE, SNAPSHOT, KMDF},
    {"KMDF.Boot.Loader", IMAGE, SNAPSHOT, KMDF},
    {"KMDF.Boot.Library", IMAGE, SNAPSHOT, KMDF},
    {"WDM.Adoption.#", ADOPT, SNAPSHOT, ADOPTION},
    {"NTServices", "Status", SNAPSHOT, OMISSION},
    {"WDMHOST", RING, EVENTS, LOG},
    {"WDMKIT", RING, EVENTS, LOG},
    {"WDMKIT.Text", RING, EVENTS, LOG},
    {"WKW120", RING, EVENTS, LOG},
    {"WKW120.Text", RING, EVENTS, LOG},
    {"WINWDM.LOG", RING, EVENTS, LOG},
    {"WINWDM.OLD", RING, EVENTS, LOG},
    {"WINWDM-SETUP.LOG", "Line.# Count Omitted Status", SNAPSHOT, LOG},
    {"WWSETUP.LOG", "Line.# Count Omitted Status", SNAPSHOT, LOG}
};
#undef ADOPT
#undef RING
#undef IMAGE

static const char *const sections[] = {
    "", "[Event log rings]", "[Install/config snapshot]"
};

WkInfoSystem WkInfoChoose(int nineX, unsigned major, unsigned minor, unsigned build)
{
    if (!nineX && major == 5) return minor == 0 ? WK_INFO_2000 : WK_INFO_NT5;
    if (nineX && major == 4) {
        if (minor == 10) return build >= 2222 ? WK_INFO_98SE : WK_INFO_98FE;
        if (minor == 90) return WK_INFO_ME;
    }
    return WK_INFO_OLD;
}

int WkInfoNineX(WkInfoSystem system)
{
    return system >= WK_INFO_98FE && system <= WK_INFO_ME;
}

typedef struct Row Row;
typedef struct Group Group;
struct Row {
    const KeyRule *rule;
    const char *source, *field, *value;
    Row *next;
};
struct Group {
    const char *label;
    unsigned kind;
    Row *first, *last;
    Group *members, *lastMember, *nextMember;
};
struct WkInfoReport {
    Row *rows;
    Group *groups;
    Group **index;
    size_t rowCount, groupCount, slots;
    int denied;
};

static int digit(char c)
{
    return c >= '0' && c <= '9';
}

static const char *match(const char *p, const char *pattern, const char *end)
{
    while (pattern < end) {
        if (*pattern == '#') {
            if (!digit(*p)) return NULL;
            do { ++p; } while (digit(*p));
        } else if (*p++ != *pattern) return NULL;
        ++pattern;
    }
    return p;
}

static const KeyRule *ruleFor(const char *key, unsigned section, const char **field)
{
    size_t i;
    for (i = 0; i < sizeof(rules) / sizeof(rules[0]); ++i) {
        const KeyRule *r = &rules[i];
        const char *start, *end, *suffix;
        if (r->section != section) continue;
        suffix = match(key, r->source, r->source + strlen(r->source));
        if (!suffix || (*r->source && *suffix++ != '.')) continue;
        for (start = r->fields; *start; start = *end ? end + 1 : end) {
            const char *tail;
            end = start;
            while (*end && *end != ' ') ++end;
            tail = match(suffix, start, end);
            if (tail && !*tail) {
                *field = suffix;
                return r;
            }
        }
    }
    return NULL;
}

static int equal(const char *a, const char *b)
{
    return a && !strcmp(a, b);
}

static int omitted(const char *value)
{
    return value && !strncmp(value, "not available: ", sizeof("not available: ") - 1);
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

static int sameName(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) { ++a; ++b; }
    return lower(*a) == lower(*b);
}

static Group *groupFor(WkInfoReport *r, const char *label, unsigned kind)
{
    const char *p;
    size_t slot = kind;
    for (p = label; *p; ++p) slot = slot * 31 + (unsigned char)lower(*p);
    slot &= r->slots - 1;
    while (r->index[slot]) {
        Group *g = r->index[slot];
        if (g->kind == kind && sameName(g->label, label)) return g;
        slot = (slot + 1) & (r->slots - 1);
    }
    r->index[slot] = &r->groups[r->groupCount++];
    r->index[slot]->label = label;
    r->index[slot]->kind = kind;
    return r->index[slot];
}

static const char *fieldOf(const Group *g, const char *name)
{
    const Row *row;
    for (row = g->first; row; row = row->next)
        if (equal(row->field, name)) return row->value;
    return NULL;
}

static int current(const Group *g)
{
    return equal(fieldOf(g, "Binding"), "current");
}

static const char *imageLeaf(const char *leaf)
{
    const char *p;
    if (!leaf || omitted(leaf) || !*leaf) return NULL;
    /* Keep file leaves confined to the collector's display shape. */
    for (p = leaf; *p; ++p)
        if (!digit(*p) && !(lower(*p) >= 'a' && lower(*p) <= 'z') &&
            !strchr("-_.~", *p)) return NULL;
    return p - leaf > 4 && p - leaf <= 120 && sameName(p - 4, ".sys") ? leaf : NULL;
}

static const char *vendor(const Group *g)
{
    return imageLeaf(fieldOf(g, "File"));
}

/* First validate CRLF without reading beyond the file. The terminating
 * CR and LF become NULs, so even the last record is a bounded C string. */
static int terminateLines(char *input, size_t bytes)
{
    size_t n = 0, length = 0;
    while (n < bytes) {
        unsigned char c = input[n];
        if (c == '\r' && n + 1 < bytes && input[n + 1] == '\n') {
            input[n++] = 0;
            input[n++] = 0;
            length = 0;
        } else {
            if (c < 32 || c > 126 || ++length > 1200) return 0;
            ++n;
        }
    }
    return !length;
}

static unsigned scan(char *line, const char *end, WkInfoReport *report, size_t *count)
{
    unsigned section = HEADER, known = HEADER;
    while (line < end) {
        char *next = line + strlen(line) + 2;
        if (line[0] == '[') {
            if (known < SNAPSHOT && equal(line, sections[known + 1])) section = ++known;
            else {
                /* An older collector can put an extra section before the
                 * snapshot. Ignore its rows until the next known section. */
                unsigned i;
                for (i = EVENTS; i <= SNAPSHOT; ++i)
                    if (equal(line, sections[i])) return HEADER;
                section = SNAPSHOT + 1;
            }
        } else {
            char *split = strchr(line, '=');
            if (split) {
                const char *field, *value = split + 1;
                const KeyRule *rule;
                *split = 0;
                rule = ruleFor(line, section, &field);
                if (!report) {
                    if (rule) ++*count;
                    *split = '=';
                } else if (rule) {
                    Row *row = &report->rows[report->rowCount++];
                    row->rule = rule;
                    row->source = "";
                    row->field = field;
                    row->value = value;
                    if (*rule->source) {
                        ((char *)field)[-1] = 0;
                        row->source = line;
                    }
                    if (equal(value, "not available: access denied")) report->denied = 1;
                    if (rule->kind == ADOPTION) {
                        Group *g = groupFor(report, row->source, ADOPTION);
                        if (g->last) g->last->next = row;
                        else g->first = row;
                        g->last = row;
                    }
                }
            }
        }
        line = next;
    }
    return known;
}

WkInfoParseResult WkInfoParse(char *input, size_t bytes, WkInfoAlloc alloc,
                            WkInfoReport **result, char format[11])
{
    static const char header[] = "RDC WinWDM diagnostic report\r\nFormat=";
    char *version, *p;
    const char *end;
    size_t count = 0, slots = 2, size, i, groups;
    WkInfoReport *r;
    *result = NULL;
    *format = 0;
    if (bytes <= sizeof(header) + 1 || bytes > WK_INFO_REPORT_CAP ||
        memcmp(input, header, sizeof(header) - 1)) return WK_INFO_INVALID;
    end = input + bytes;
    p = version = input + sizeof(header) - 1;
    while (p < end && digit(*p)) ++p;
    if (p == version || p - version > 10 || end - p < 2 || p[0] != '\r' || p[1] != '\n')
        return WK_INFO_INVALID;
    if (p - version != 1 || *version != '1') {
        memcpy(format, version, (size_t)(p - version));
        format[p - version] = 0;
        return WK_INFO_UNSUPPORTED;
    }
    if (!terminateLines(input, bytes) || scan(p + 2, end, NULL, &count) != SNAPSHOT)
        return WK_INFO_INVALID;
    while (slots < 4 * count) slots *= 2;
    size = sizeof(*r) + count * sizeof(Row) + 2 * count * sizeof(Group) + slots * sizeof(Group *);
    r = alloc(size);
    if (!r) return WK_INFO_NO_MEMORY;
    memset(r, 0, size);
    r->rows = (Row *)(r + 1);
    r->groups = (Group *)(r->rows + count);
    r->index = (Group **)(r->groups + 2 * count);
    r->slots = slots;
    scan(p + 2, end, r, NULL);
    groups = r->groupCount;
    for (i = 0; i < groups; ++i) {
        Group *g = &r->groups[i], *driver;
        const char *file;
        if (g->kind != ADOPTION || !(file = vendor(g))) continue;
        driver = groupFor(r, file, DRIVER);
        if (driver->lastMember) driver->lastMember->nextMember = g;
        else driver->members = g;
        driver->lastMember = g;
    }
    *result = r;
    return WK_INFO_VALID;
}

void WkInfoRelease(WkInfoReport *report, WkInfoFree release)
{
    if (report) release(report);
}

typedef struct {
    char *text;
    size_t size, used;
    int dropped;
} Output;

static void add(Output *out, const char *s)
{
    size_t n = strlen(s), drop;
    if (n >= out->size) return;
    if (n >= out->size - out->used) {
        /* Retain a tail of complete lines if constructed text expands past
         * the work buffer. Compact in batches to keep the scan linear. */
        drop = out->used / 2;
        if (drop < n - (out->size - out->used) + 1)
            drop = n - (out->size - out->used) + 1;
        while (drop < out->used && out->text[drop - 1] != '\n') ++drop;
        out->used -= drop;
        memmove(out->text, out->text + drop, out->used);
        out->dropped = 1;
    }
    memcpy(out->text + out->used, s, n + 1);
    out->used += n;
}

static void line(Output *out, const char *name, const char *value)
{
    if (!value) return;
    if (name && *name) {
        add(out, name);
        add(out, ": ");
    }
    add(out, value);
    add(out, "\r\n");
}

static void rowLine(Output *out, const Row *row)
{
    if (*row->source) {
        add(out, row->source);
        add(out, ".");
    }
    line(out, row->field, row->value);
}

static void countLine(Output *out, const char *name, size_t count)
{
    char buf[16], *p = buf + sizeof(buf);
    *--p = 0;
    do {
        *--p = (char)('0' + count % 10);
        count /= 10;
    } while (count);
    line(out, name, p);
}

static const char *valueOf(const WkInfoReport *r, const char *source, const char *field)
{
    size_t i;
    for (i = 0; i < r->rowCount; ++i)
        if (equal(r->rows[i].source, source) && equal(r->rows[i].field, field))
            return r->rows[i].value;
    return NULL;
}

static int installed(const WkInfoReport *r, const char *source, const char *field)
{
    const char *v = valueOf(r, source, field);
    return equal(v, "1") || equal(v, "2") || equal(v, "3") || equal(v, "4");
}

static int kmdfInstalled(const WkInfoReport *r)
{
    const char *v = valueOf(r, "KMDF", "KitVersion");
    return equal(v, "1.9") || equal(v, "1.11") ||
           equal(valueOf(r, "KMDF", "Ownership"), "recorded");
}

void WkInfoComponents(const WkInfoReport *r, WkInfoSystem system, char *out, size_t capacity)
{
    Output text;
    size_t i;
    int optional = 0;
    if (!capacity) return;
    text.text = out; text.size = capacity; text.used = 0; text.dropped = 0;
    *out = 0;
    if (system == WK_INFO_98FE)
        add(&text, "Windows 98 First Edition runs WDM drivers itself.");
    else
        add(&text, "This system runs WDM drivers itself.");
    if (!r) return;
    if (equal(valueOf(r, "KMDF", "Route"), "own") || equal(valueOf(r, "KMDF.Configured", "Framework"), "own")) {
        add(&text, " The own KMDF framework is installed.");
        optional = 1;
    } else if (kmdfInstalled(r)) {
        add(&text, " The KMDF framework is installed.");
        optional = 1;
    }
    if (installed(r, "WdmKit", "Wdm120Supplement")) {
        add(&text, " The WDM 1.20 supplement is installed.");
        optional = 1;
    }
    if (installed(r, "WdmKit", "Wdm600Files")) {
        add(&text, " The WDM 6.00 files are installed.");
        optional = 1;
    }
    if (!optional) {
        for (i = 0; i < r->rowCount; ++i) {
            const Row *row = &r->rows[i];
            if ((row->rule->kind == COMPONENT || row->rule->kind == KMDF) &&
                equal(row->value, "not available: access denied")) {
                add(&text, " Installed components: not available: access denied.");
                return;
            }
        }
        add(&text, " No optional component is installed.");
    }
}

static void configured(Output *out, const Row *row)
{
    unsigned number = 0, fraction;
    char version[5];
    const char *p = row->value;
    if (equal(row->field, "WdmMaxLevel")) {
        while (digit(*p) && number < 0x700) number = number * 10 + (*p++ - '0');
        if (*row->value && !*p && number && number <= 0x620) {
            fraction = 10 * ((number >> 4) & 15) + (number & 15);
            if (fraction < 100) {
                version[0] = (char)('0' + (number >> 8));
                version[1] = '.';
                version[2] = (char)('0' + fraction / 10);
                version[3] = (char)('0' + fraction % 10);
                version[4] = 0;
                add(out, row->source);
                add(out, ".");
                line(out, row->field, version);
                return;
            }
        }
    }
    rowLine(out, row);
}

static int showLog(const WkInfoReport *r, WkInfoSystem system, const Row *row)
{
    return row->rule->kind == LOG &&
           (system != WK_INFO_98FE || strncmp(row->source, "WKW120", 6) ||
            installed(r, "WdmKit", "Wdm120Supplement") || omitted(row->value));
}

static void summary(const WkInfoReport *r, WkInfoSystem system, Output *out)
{
    size_t i, drivers = 0, shown = 0;
    const char *lastLog = NULL;
    const char *kmdfRoute = valueOf(r, "KMDF", "Route");
    line(out, "Kit version", valueOf(r, "", "CollectorVersion"));
    line(out, "System", valueOf(r, "", "SystemVersion"));
    line(out, NULL, "\r\nConfigured levels and components");
    for (i = 0; i < r->rowCount; ++i) {
        const Row *row = &r->rows[i];
        if ((row->rule->kind == SUMMARY && *row->source) || row->rule->kind == COMPONENT)
            configured(out, row);
    }
    for (i = 0; i < r->groupCount; ++i) {
        const Group *g = &r->groups[i], *member;
        if (g->kind != DRIVER) continue;
        for (member = g->members; member; member = member->nextMember)
            if (current(member)) {
                ++drivers;
                break;
            }
    }
    add(out, "\r\n");
    countLine(out, "Adopted drivers", drivers);
    line(out, "KMDF", kmdfRoute ? kmdfRoute : valueOf(r, "KMDF", "Status"));
    line(out, "KMDF kit version", valueOf(r, "KMDF", "KitVersion"));
    for (i = 0; i < r->rowCount; ++i) {
        const Row *row = &r->rows[i];
        if (showLog(r, system, row) && !equal(lastLog, row->source) &&
            (equal(row->field, "Count") || equal(row->field, "Retained"))) {
            line(out, "Available log", row->source);
            lastLog = row->source;
        }
    }
    line(out, NULL, "\r\nThe drivers listed here use RDC WinWDM");
    for (i = 0; i < r->groupCount && shown < 8; ++i) {
        const Group *g = &r->groups[i];
        const char *file;
        if (g->kind != ADOPTION || !current(g) || !(file = vendor(g))) continue;
        ++shown;
        line(out, file, "WDM 1.20 driver");
        if (system != WK_INFO_OLD) line(out, "  Route", "WDM 1.20 supplement");
        line(out, "  Framework", fieldOf(g, "Framework"));
    }
    if (!shown) line(out, NULL, "None.");
}

static void driverDetails(const Group *g, WkInfoSystem system, Output *out)
{
    line(out, g->label, "WDM 1.20 driver");
    if (system != WK_INFO_OLD) line(out, "  Route", "WDM 1.20 supplement");
    line(out, "  Version", fieldOf(g, "Version"));
    line(out, "  Status", fieldOf(g, "Status"));
    line(out, "  Binding", equal(fieldOf(g, "Binding"), "stale or pending") ?
         "installed, not adopted yet" : fieldOf(g, "Binding"));
}

static void drivers(const WkInfoReport *r, WkInfoSystem system, Output *out)
{
    size_t i;
    int found = 0;
    for (i = 0; i < r->groupCount; ++i) {
        const Group *g = &r->groups[i], *member;
        if (g->kind == ADOPTION && !vendor(g)) {
            driverDetails(g, system, out);
            add(out, "\r\n");
            found = 1;
        }
        if (g->kind != DRIVER) continue;
        found = 1;
        line(out, NULL, g->label);
        for (member = g->members; member; member = member->nextMember)
            driverDetails(member, system, out);
        add(out, "\r\n");
    }
    if (!found) line(out, NULL, "None.");
}

static int microsoft(const char *route)
{
    return equal(route, "microsoft") || equal(route, "Microsoft KMDF built into Windows");
}

/* Record 0180, section 3.5: Microsoft's pair on Windows 95, 98 and Me is not
 * used; this line says what Setup does with it. */
static void legacyKmdf(Output *out, const char *legacy)
{
    if (equal(legacy, "removable"))
        line(out, NULL, "Microsoft's KMDF files from an earlier kit are present and not used. "
                        "Setup can remove them and reports the result.");
    else if (equal(legacy, "extraction"))
        line(out, NULL, "An interrupted extraction of Microsoft's KMDF files is pending. "
                        "Setup recovers it and reports the result.");
    else if (equal(legacy, "kept"))
        line(out, NULL, "Microsoft's KMDF files are present and not used. Setup does not remove them.");
    else if (legacy)
        line(out, "KMDF.Legacy", legacy);
}

static void kmdf(const WkInfoReport *r, WkInfoSystem system, Output *out)
{
    size_t i;
    int hasMicrosoft = 0, found = 0;
    /* On Windows 95, 98 and Me Microsoft's pair is never the framework in use
     * nor Setup's installation. */
    int nineX = WkInfoNineX(system) || valueOf(r, "KMDF", "Legacy");
    const char *route = valueOf(r, "KMDF", "Boot.Decision");
    if (!route || omitted(route)) route = valueOf(r, "KMDF", "Boot.Route");
    if (!route || omitted(route)) route = valueOf(r, "KMDF", "Route");
    hasMicrosoft = microsoft(route);
    if (!kmdfInstalled(r) && !equal(route, "own") &&
        !equal(valueOf(r, "KMDF", "Ownership"), "not available: access denied"))
        line(out, NULL, "KMDF framework (optional) was not installed by Setup.");
    for (i = 0; i < r->rowCount; ++i) {
        const Row *row = &r->rows[i];
        if (row->rule->kind != KMDF) continue;
        if (equal(row->source, "KMDF") && equal(row->field, "Legacy"))
            legacyKmdf(out, row->value);
        else if (equal(row->field, "Ownership") && equal(row->value, "recorded")) {
            if (!nineX) line(out, "KMDF ownership", "installed by Setup");
        }
        else if (equal(row->field, "PendingRoute") && equal(row->value, "own"))
            line(out, "Pending route for the next boot", "own");
        else if (!equal(row->field, "File") || imageLeaf(row->value) || omitted(row->value))
            rowLine(out, row);
    }
    line(out, NULL, "\r\nUsed by:");
    for (i = 0; i < r->groupCount; ++i) {
        const Group *g = &r->groups[i], *member;
        int usedBy = 0;
        if (g->kind != DRIVER) continue;
        for (member = g->members; member; member = member->nextMember) {
            const char *framework;
            if (!current(member) || !equal(fieldOf(member, "Kmdf"), "1")) continue;
            framework = fieldOf(member, "Framework");
            if (microsoft(framework)) hasMicrosoft = 1;
            if (equal(framework, "own")) usedBy = 1;
        }
        if (usedBy) {
            line(out, NULL, g->label);
            found = 1;
        }
    }
    if (!found) line(out, NULL, "None.");
    if (hasMicrosoft && !nineX) line(out, NULL, "\r\nMicrosoft's framework is used.");
    for (i = 0; i < r->groupCount; ++i) {
        const Group *g = &r->groups[i];
        const char *file, *framework, *kmdfValue;
        if (g->kind != ADOPTION) continue;
        file = vendor(g);
        if (!file) file = g->label;
        framework = fieldOf(g, "Framework");
        kmdfValue = fieldOf(g, "Kmdf");
        if (omitted(framework)) line(out, file, framework);
        if (omitted(kmdfValue)) line(out, file, kmdfValue);
    }
}

static void logs(const WkInfoReport *r, WkInfoSystem system, Output *out)
{
    size_t i;
    for (i = 0; i < r->rowCount; ++i)
        if (showLog(r, system, &r->rows[i])) rowLine(out, &r->rows[i]);
    line(out, NULL, "\r\nSetup logs come from your own %TEMP%. Logs from Setup run as another user may be unavailable.");
    line(out, NULL, "To attach this to a field report, run HOSTCTL log collect REPORT.TXT.");
}

static void truncateView(Output *out, size_t limit)
{
    static const char notice[] = "For the full report, run HOSTCTL log collect REPORT.TXT.\r\n\r\n";
    const char *start;
    size_t tail;
    if (limit <= sizeof(notice) || (!out->dropped && out->used < limit)) return;
    start = out->text;
    if (out->used + sizeof(notice) > limit) {
        start += out->used + sizeof(notice) - limit;
        while (*start && start[-1] != '\n') ++start;
    }
    tail = strlen(start);
    memmove(out->text + sizeof(notice) - 1, start, tail + 1);
    memcpy(out->text, notice, sizeof(notice) - 1);
}

void WkInfoRender(const WkInfoReport *r, WkInfoSystem system, WkInfoView view,
                 char *out, size_t capacity)
{
    Output text;
    if (!capacity) return;
    text.text = out; text.size = capacity; text.used = 0; text.dropped = 0;
    *out = 0;
    if (!r) return;
    switch (view) {
    case WK_INFO_SUMMARY: summary(r, system, &text); break;
    case WK_INFO_DRIVERS: drivers(r, system, &text); break;
    case WK_INFO_KMDF: kmdf(r, system, &text); break;
    case WK_INFO_LOGS: logs(r, system, &text); break;
    default: break;
    }
    if (r->denied)
        line(&text, NULL, "\r\nRun RDC WinWDM Info as an administrator to see the unavailable details.");
    truncateView(&text, WkInfoNineX(system) && capacity > WK_INFO_9X_CAP ? WK_INFO_9X_CAP : capacity);
}
