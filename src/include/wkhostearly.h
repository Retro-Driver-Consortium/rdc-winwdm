/* The driver host's early start on Windows NT 3.1 to 4.0 (design record
 * 0190): WDMHOST started after the system's own keyboard and pointer ports
 * and before kbdclass and mouclass, so that these find the ports of a
 * hosted USB keyboard, mouse or touch screen. The kit sets it wherever it
 * makes or upgrades the service; HOSTCTL early on and off are the user's.
 * No system header is needed: the caller gives the registry through
 * WK_EARLY_OPS, so HOSTCTL and the host test compile the same rules.
 *
 * Two keys are touched: Services\WDMHOST itself and its subkey EarlyStart,
 * the record. Its State says what was begun, so the next call that changes
 * the setting finishes a run that was stopped anywhere. NT writes a hive out
 * whole and in the order of the writes, so one flush at the end is enough. */
#ifndef WKHOSTEARLY_H
#define WKHOSTEARLY_H

#define WK_EARLY_GROUP "Keyboard Port"
#define WK_EARLY_KEY "EarlyStart"
#define WK_EARLY_TEXT 256
#define WK_EARLY_LIST 4096

enum { WK_EARLY_SERVICE, WK_EARLY_RECORD };             /* which key */
/* What a read says. OTHER: a value this code could not put back as it was,
 * of another type or a text that is not plain ASCII. */
enum { WK_EARLY_ABSENT, WK_EARLY_FOUND, WK_EARLY_OTHER, WK_EARLY_BAD };

typedef enum {
    WK_EARLY_DONE,          /* the setting is as asked; *changed says whether a value was written */
    WK_EARLY_KEPT,          /* a start value somebody else chose was left as found */
    WK_EARLY_USER_OFF,      /* automatic: the user turned it off, nothing was changed */
    WK_EARLY_HELD,          /* Start is 0: the PC starts from USB, nothing was changed */
    WK_EARLY_NO_HOST,       /* no WDMHOST service */
    WK_EARLY_DISABLED,      /* Start is 4 */
    WK_EARLY_OLD_HOST,      /* the service's WDMHOST.SYS is not this kit's */
    WK_EARLY_NO_ORDER,      /* the system's list does not put the group before both classes */
    WK_EARLY_FAILED         /* a read or write failed; run it again */
} WK_EARLY_RESULT;

/* number and text answer one of the four above. The set calls and remove
 * answer 1 for success; removing what is absent is a success. order gives
 * ServiceGroupOrder's List as a multi-string ended by two zeros. */
typedef struct {
    void *context;
    int (*number)(void *, int key, const char *name, unsigned long *value);
    int (*text)(void *, int key, const char *name, char *value, unsigned capacity);
    int (*setNumber)(void *, int key, const char *name, unsigned long value);
    int (*setText)(void *, int key, const char *name, const char *value);
    int (*remove)(void *, int key, const char *name);
    int (*flush)(void *);
    int (*order)(void *, char *list, unsigned capacity);
    int (*host)(void *);    /* 1 when the service's host may start early, 0 when it is another one, -1 not readable */
} WK_EARLY_OPS;

static int wkEarlySame(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y) return 0;
        if (!x) return 1;
    }
}

/* Whether the list puts the group before both class groups. */
static int WkEarlyOrder(const char *list)
{
    int at = 0, group = -1, keyboard = -1, pointer = -1;
    for (; *list; ++at) {
        if (group < 0 && wkEarlySame(list, WK_EARLY_GROUP)) group = at;
        if (keyboard < 0 && wkEarlySame(list, "Keyboard Class")) keyboard = at;
        if (pointer < 0 && wkEarlySame(list, "Pointer Class")) pointer = at;
        while (*list) ++list;
        ++list;
    }
    return group >= 0 && keyboard > group && pointer > group;
}

/* The service's Start, or why the setting has to stay away from it. */
static WK_EARLY_RESULT WkEarlyStart(const WK_EARLY_OPS *o, unsigned long *start)
{
    int state = o->number(o->context, WK_EARLY_SERVICE, "Start", start);
    if (state == WK_EARLY_ABSENT) return WK_EARLY_NO_HOST;
    if (state != WK_EARLY_FOUND) return WK_EARLY_FAILED;
    return *start == 0 ? WK_EARLY_HELD : WK_EARLY_DONE;
}

static int wkEarlyExact(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

/* 1 when the service has what WkEarlyOn writes, 0 when not, -1 not readable. */
static int WkEarlyApplied(const WK_EARLY_OPS *o)
{
    char group[WK_EARLY_TEXT];
    unsigned long start, tag;
    int state, grouped, tagged;
    if ((state = o->number(o->context, WK_EARLY_SERVICE, "Start", &start)) == WK_EARLY_BAD ||
        (grouped = o->text(o->context, WK_EARLY_SERVICE, "Group", group, sizeof(group))) == WK_EARLY_BAD ||
        (tagged = o->number(o->context, WK_EARLY_SERVICE, "Tag", &tag)) == WK_EARLY_BAD) return -1;
    return state == WK_EARLY_FOUND && start == 1 && tagged == WK_EARLY_ABSENT &&
        grouped == WK_EARLY_FOUND && wkEarlySame(group, WK_EARLY_GROUP);
}

/* The record's State. The earlier values are complete whenever there is one. */
enum { WK_EARLY_NONE, WK_EARLY_SETTING, WK_EARLY_SET, WK_EARLY_GOING_BACK };

/* A number of the record, 0 when it is absent; answers 0 when it cannot be
 * read or is of another type. */
static int WkEarlyRecord(const WK_EARLY_OPS *o, const char *name, unsigned long *value)
{
    int state = o->number(o->context, WK_EARLY_RECORD, name, value);
    if (state != WK_EARLY_FOUND) *value = 0;
    return state <= WK_EARLY_FOUND;
}

typedef struct {
    char group[WK_EARLY_TEXT];
    unsigned long start, tag;
    int grouped, tagged;
} WK_EARLY_VALUES;

static int wkEarlyRead(const WK_EARLY_OPS *o, WK_EARLY_VALUES *v, int record)
{
    int key = record ? WK_EARLY_RECORD : WK_EARLY_SERVICE;
    int worst = record ? WK_EARLY_FOUND : WK_EARLY_OTHER;       /* the record holds nothing of another type */
    return o->number(o->context, key, record ? "PreviousStart" : "Start", &v->start) == WK_EARLY_FOUND &&
        (v->grouped = o->text(o->context, key, record ? "PreviousGroup" : "Group", v->group, sizeof(v->group)))
            <= worst &&
        (v->tagged = o->number(o->context, key, record ? "PreviousTag" : "Tag", &v->tag)) <= worst;
}

/* Copy the values into the record, absent ones as absent, and begin. */
static int wkEarlySave(const WK_EARLY_OPS *o, const WK_EARLY_VALUES *v)
{
    return o->setNumber(o->context, WK_EARLY_RECORD, "PreviousStart", v->start) &&
        (v->grouped == WK_EARLY_FOUND ? o->setText(o->context, WK_EARLY_RECORD, "PreviousGroup", v->group) :
                                        o->remove(o->context, WK_EARLY_RECORD, "PreviousGroup")) &&
        (v->tagged == WK_EARLY_FOUND ? o->setNumber(o->context, WK_EARLY_RECORD, "PreviousTag", v->tag) :
                                       o->remove(o->context, WK_EARLY_RECORD, "PreviousTag")) &&
        o->setNumber(o->context, WK_EARLY_RECORD, "State", WK_EARLY_SETTING);
}

/* Where the service's value stands against the record: its earlier value,
 * the one WkEarlyOn writes, both, or somebody else's (0). */
enum { WK_EARLY_IS_BEFORE = 1, WK_EARLY_IS_OURS = 2 };
static int wkEarlyStartIs(const WK_EARLY_VALUES *now, const WK_EARLY_VALUES *before)
{ return (now->start == before->start ? WK_EARLY_IS_BEFORE : 0) | (now->start == 1 ? WK_EARLY_IS_OURS : 0); }
static int wkEarlyGroupIs(const WK_EARLY_VALUES *now, const WK_EARLY_VALUES *before)
{
    return (now->grouped == before->grouped &&
            (now->grouped == WK_EARLY_ABSENT || (now->grouped == WK_EARLY_FOUND && wkEarlyExact(now->group, before->group))) ?
            WK_EARLY_IS_BEFORE : 0) |
        (now->grouped == WK_EARLY_FOUND && wkEarlyExact(now->group, WK_EARLY_GROUP) ? WK_EARLY_IS_OURS : 0);
}
static int wkEarlyTagIs(const WK_EARLY_VALUES *now, const WK_EARLY_VALUES *before)
{
    return (now->tagged == before->tagged &&
            (now->tagged == WK_EARLY_ABSENT || (now->tagged == WK_EARLY_FOUND && now->tag == before->tag)) ?
            WK_EARLY_IS_BEFORE : 0) |
        (now->tagged == WK_EARLY_ABSENT ? WK_EARLY_IS_OURS : 0);
}

/* 1 when a stopped WkEarlyOn left the service as it is now: it writes Tag,
 * Group and Start in this order, and with Start it is Applied. Anything
 * else was changed by somebody since. */
static int wkEarlyHalfway(const WK_EARLY_VALUES *now, const WK_EARLY_VALUES *before)
{
    int group = wkEarlyGroupIs(now, before), tag = wkEarlyTagIs(now, before);
    return (wkEarlyStartIs(now, before) & WK_EARLY_IS_BEFORE) && tag &&
        ((group & WK_EARLY_IS_BEFORE) || (group && (tag & WK_EARLY_IS_OURS)));
}

/* 1 when an on or off was stopped and the next one has to finish it, -1
 * when that cannot be read. */
static int WkEarlyUnfinished(const WK_EARLY_OPS *o)
{
    unsigned long off, state;
    if (!WkEarlyRecord(o, "UserOff", &off) || !WkEarlyRecord(o, "State", &state)) return -1;
    return state == WK_EARLY_SETTING || state == WK_EARLY_GOING_BACK || (off && state);
}

/* Put the earlier values back in the order Start, Group, Tag and end the
 * record, State first: without it the rest says nothing. A value that is
 * somebody else's stays (*kept). */
static int wkEarlyBack(const WK_EARLY_OPS *o, int *changed, int *kept)
{
    static const char *const values[] = { "State", "PreviousStart", "PreviousGroup", "PreviousTag" };
    WK_EARLY_VALUES now, before;
    unsigned long state;
    int start, group, tag;
    unsigned i;
    if (!WkEarlyRecord(o, "State", &state) || !wkEarlyRead(o, &now, 0) || !wkEarlyRead(o, &before, 1)) return 0;
    start = wkEarlyStartIs(&now, &before);
    group = wkEarlyGroupIs(&now, &before);
    tag = wkEarlyTagIs(&now, &before);
    if (state == WK_EARLY_SETTING) {
        /* A stopped on: Start comes after the Group, in whatever letters, and
         * the Group after the Tag went. What stands before its turn is
         * somebody else's, and the record says so before it says going back. */
        if (start == WK_EARLY_IS_OURS && !((tag & WK_EARLY_IS_OURS) && now.grouped == WK_EARLY_FOUND &&
                                           wkEarlySame(now.group, WK_EARLY_GROUP))) {
            if (!o->setNumber(o->context, WK_EARLY_RECORD, "PreviousStart", now.start)) return 0;
            start = 0;
        }
        if (group == WK_EARLY_IS_OURS && !(tag & WK_EARLY_IS_OURS)) {
            if (!o->setText(o->context, WK_EARLY_RECORD, "PreviousGroup", now.group)) return 0;
            group = 0;
        }
    }
    if (!o->setNumber(o->context, WK_EARLY_RECORD, "State", WK_EARLY_GOING_BACK)) return 0;
    *kept |= !start || !group || !tag;
    if (start == WK_EARLY_IS_OURS) {
        *changed = 1;
        if (!o->setNumber(o->context, WK_EARLY_SERVICE, "Start", before.start)) return 0;
    }
    if (group == WK_EARLY_IS_OURS) {
        *changed = 1;
        if (!(before.grouped == WK_EARLY_FOUND ? o->setText(o->context, WK_EARLY_SERVICE, "Group", before.group) :
                                                 o->remove(o->context, WK_EARLY_SERVICE, "Group"))) return 0;
    }
    if (tag == WK_EARLY_IS_OURS) {
        *changed = 1;
        if (!o->setNumber(o->context, WK_EARLY_SERVICE, "Tag", before.tag)) return 0;
    }
    for (i = 0; i < sizeof(values) / sizeof(values[0]); ++i)
        if (!o->remove(o->context, WK_EARLY_RECORD, values[i])) return 0;
    return 1;
}

/* What stands against an on, whoever asks. */
static WK_EARLY_RESULT wkEarlyRefused(const WK_EARLY_OPS *o, const WK_EARLY_VALUES *now)
{
    static char list[WK_EARLY_LIST];
    int host;
    if (now->grouped == WK_EARLY_OTHER || now->tagged == WK_EARLY_OTHER) return WK_EARLY_KEPT;
    if ((host = o->host(o->context)) != 1) return host ? WK_EARLY_FAILED : WK_EARLY_OLD_HOST;
    if (!o->order(o->context, list, sizeof(list))) return WK_EARLY_FAILED;
    return WkEarlyOrder(list) ? WK_EARLY_DONE : WK_EARLY_NO_ORDER;
}

/* AUTOMATIC is the kit's own call. It leaves alone what the user turned off
 * or chose: a group, a tag, Start 2 (HOSTCTL boot auto), or anything changed
 * since the setting was begun. HOSTCTL early on is the other one: it sets
 * the values whatever they are, unless one could not be put back later (of
 * another type, or a text that is not plain ASCII), and forgets an earlier
 * off. */
static WK_EARLY_RESULT WkEarlyOn(const WK_EARLY_OPS *o, int automatic, int *changed)
{
    WK_EARLY_VALUES now, before;
    unsigned long start, off, state;
    WK_EARLY_RESULT result;
    int kept = 0, applied;
    *changed = 0;
    result = WkEarlyStart(o, &start);
    if (result != WK_EARLY_DONE) return result;
    if (!WkEarlyRecord(o, "UserOff", &off) || !WkEarlyRecord(o, "State", &state)) return WK_EARLY_FAILED;
    if (!automatic) {       /* a refusal of the user's on changes nothing, a stopped off included */
        if (!wkEarlyRead(o, &now, 0)) return WK_EARLY_FAILED;
        if (now.start == 4) return WK_EARLY_DISABLED;
        if ((result = wkEarlyRefused(o, &now)) != WK_EARLY_DONE) return result;
    }
    if (state == WK_EARLY_GOING_BACK || (off && state)) {   /* finish an off that was stopped */
        if (!wkEarlyBack(o, changed, &kept) || !o->flush(o->context)) return WK_EARLY_FAILED;
        state = WK_EARLY_NONE;
    }
    if (automatic && off) return WK_EARLY_USER_OFF;
    if (!wkEarlyRead(o, &now, 0) || (applied = WkEarlyApplied(o)) < 0) return WK_EARLY_FAILED;
    if (automatic && now.start == 4) return WK_EARLY_DISABLED;
    if (state == WK_EARLY_SETTING && !wkEarlyRead(o, &before, 1)) return WK_EARLY_FAILED;
    if (automatic && !applied) {
        if (state == WK_EARLY_SET) return WK_EARLY_KEPT;
        if (state == WK_EARLY_SETTING) {
            if (!wkEarlyHalfway(&now, &before)) return WK_EARLY_KEPT;
        } else if (now.start == 2 || now.grouped != WK_EARLY_ABSENT || now.tagged != WK_EARLY_ABSENT)
            return WK_EARLY_KEPT;
    }
    if (automatic && (result = wkEarlyRefused(o, &now)) != WK_EARLY_DONE) return result;
    if (off && !o->remove(o->context, WK_EARLY_RECORD, "UserOff")) return WK_EARLY_FAILED;
    if (!applied && state && !(state == WK_EARLY_SETTING && wkEarlyHalfway(&now, &before))) {
        /* Changed by hand since: first back, their values left, so that the
         * record is whole again and a stop is seen. */
        if (!wkEarlyBack(o, changed, &kept) || !wkEarlyRead(o, &now, 0)) return WK_EARLY_FAILED;
        state = WK_EARLY_NONE;
    }
    if (!applied) {
        if (!state && !wkEarlySave(o, &now)) return WK_EARLY_FAILED;
        *changed = 1;
        /* Without a tag the host comes after the group's tagged drivers. */
        if (now.tagged == WK_EARLY_FOUND && !o->remove(o->context, WK_EARLY_SERVICE, "Tag")) return WK_EARLY_FAILED;
        if ((now.grouped != WK_EARLY_FOUND || !wkEarlySame(now.group, WK_EARLY_GROUP)) &&
            !o->setText(o->context, WK_EARLY_SERVICE, "Group", WK_EARLY_GROUP)) return WK_EARLY_FAILED;
        if (now.start != 1 && !o->setNumber(o->context, WK_EARLY_SERVICE, "Start", 1)) return WK_EARLY_FAILED;
    }
    if ((!applied || state == WK_EARLY_SETTING) &&
        !o->setNumber(o->context, WK_EARLY_RECORD, "State", WK_EARLY_SET)) return WK_EARLY_FAILED;
    /* Read back: an earlier rdc-usb-windows writes Start without the lock. */
    return o->flush(o->context) && WkEarlyApplied(o) == 1 ? WK_EARLY_DONE : WK_EARLY_FAILED;
}

/* USER: HOSTCTL early off, remembered first for the kit's later calls. Else
 * the kit is being removed; an off of the user's stays with the service.
 * KEPT also when the values stand with no record of this kit's. */
static WK_EARLY_RESULT WkEarlyOff(const WK_EARLY_OPS *o, int user, int *changed)
{
    unsigned long start, state;
    WK_EARLY_RESULT result;
    int kept;
    *changed = 0;
    result = WkEarlyStart(o, &start);
    if (result != WK_EARLY_DONE) return result;
    if (!WkEarlyRecord(o, "State", &state) || (kept = WkEarlyApplied(o)) < 0 ||
        (user && !o->setNumber(o->context, WK_EARLY_RECORD, "UserOff", 1))) return WK_EARLY_FAILED;
    if (state) {
        kept = 0;
        if (!wkEarlyBack(o, changed, &kept)) return WK_EARLY_FAILED;
    }
    return !o->flush(o->context) ? WK_EARLY_FAILED : kept ? WK_EARLY_KEPT : WK_EARLY_DONE;
}

#endif
