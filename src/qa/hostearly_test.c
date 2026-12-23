/* The early-start rules (include/wkhostearly.h, design record 0190) over a
 * registry in memory: the values written and put back, what the user chose
 * left alone, the USB boot values left alone in every order of the settings,
 * and a run stopped at each of its writes. */
#include <stdio.h>
#include <string.h>
#include "../include/wkhostearly.h"

static int checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

typedef struct { char name[64]; int number; unsigned long value; char text[128]; } Value;
typedef struct { Value v[16]; int count; } Key;
typedef struct { Key key[2], disk[2]; int writes, stopAt, badRead, other, host; const char *list; } Reg;

#define LIST40 "System Bus Extender\0SCSI miniport\0Base\0Pointer Port\0Keyboard Port\0Pointer Class\0Keyboard Class\0Video\0"
#define LIST31 "SCSI miniport\0port\0Base\0Pointer Port\0Keyboard Port\0Pointer Class\0Keyboard Class\0NDIS\0"

static Value *find(Reg *r, int key, const char *name)
{
    int i;
    for (i = 0; i < r->key[key].count; ++i)
        if (!strcmp(r->key[key].v[i].name, name)) return &r->key[key].v[i];
    return NULL;
}

/* A stopped run writes nothing from its stop on, as after a power cut. */
static int mayWrite(Reg *r) { return !(r->stopAt && ++r->writes >= r->stopAt); }

static int regNumber(void *c, int key, const char *name, unsigned long *value)
{
    Value *v;
    v = find(c, key, name);
    if (((Reg *)c)->badRead && !strcmp(name, "Start") && key == WK_EARLY_SERVICE) return WK_EARLY_BAD;
    if (!v) return WK_EARLY_ABSENT;
    if (!v->number) return WK_EARLY_OTHER;
    *value = v->value;
    return WK_EARLY_FOUND;
}

static int regText(void *c, int key, const char *name, char *value, unsigned capacity)
{
    Value *v = find(c, key, name);
    if (!v) return WK_EARLY_ABSENT;
    if (v->number || strlen(v->text) >= capacity) return WK_EARLY_OTHER;
    strcpy(value, v->text);
    return WK_EARLY_FOUND;
}

static Value *put(Reg *r, int key, const char *name)
{
    Value *v = find(r, key, name);
    if (!v) { v = &r->key[key].v[r->key[key].count++]; memset(v, 0, sizeof(*v)); strcpy(v->name, name); }
    return v;
}

static int regSetNumber(void *c, int key, const char *name, unsigned long value)
{
    Value *v;
    if (!mayWrite(c)) return 0;
    v = put(c, key, name);
    v->number = 1;
    v->value = value;
    return 1;
}

static int regSetText(void *c, int key, const char *name, const char *value)
{
    Value *v;
    if (!mayWrite(c)) return 0;
    v = put(c, key, name);
    v->number = 0;
    strcpy(v->text, value);
    return 1;
}

static int regRemove(void *c, int key, const char *name)
{
    Reg *r = c;
    Value *v = find(r, key, name);
    if (!mayWrite(r)) return 0;
    if (v) *v = r->key[key].v[--r->key[key].count];
    return 1;
}

static int regFlush(void *c)
{
    if (!mayWrite(c)) return 0;
    if (((Reg *)c)->other) put(c, WK_EARLY_SERVICE, "Start")->value = 3;   /* a program without the lock */
    memcpy(((Reg *)c)->disk, ((Reg *)c)->key, sizeof(((Reg *)c)->disk));
    return 1;
}

static int regOrder(void *c, char *list, unsigned capacity)
{
    const char *from = ((Reg *)c)->list;
    unsigned n = 0;
    if (!from) return 0;
    while (from[n] || from[n + 1]) ++n;
    if (n + 2 > capacity) return 0;
    memcpy(list, from, n + 2);
    return 1;
}

static int regHost(void *c) { return ((Reg *)c)->host; }

static WK_EARLY_OPS ops(Reg *r)
{
    WK_EARLY_OPS o = { NULL, regNumber, regText, regSetNumber, regSetText, regRemove, regFlush, regOrder, regHost };
    o.context = r;
    return o;
}

/* group NULL: none; tag 0: none. */
static void fresh(Reg *r, unsigned long start, const char *group, unsigned long tag)
{
    memset(r, 0, sizeof(*r));
    r->list = LIST40;
    r->host = 1;
    regSetNumber(r, WK_EARLY_SERVICE, "Start", start);
    regSetNumber(r, WK_EARLY_SERVICE, "Type", 1);
    if (group) regSetText(r, WK_EARLY_SERVICE, "Group", group);
    if (tag) regSetNumber(r, WK_EARLY_SERVICE, "Tag", tag);
}

/* The service key is exactly this and nothing else. */
static int isService(Reg *r, unsigned long start, const char *group, unsigned long tag)
{
    Value *s = find(r, 0, "Start"), *g = find(r, 0, "Group"), *t = find(r, 0, "Tag");
    return s && s->number && s->value == start && find(r, 0, "Type") &&
        (group ? g && !g->number && !strcmp(g->text, group) : !g) &&
        (tag ? t && t->number && t->value == tag : !t) &&
        r->key[0].count == 2 + (group != NULL) + (tag != 0);
}

/* What a run calls done is on the disk. */
static WK_EARLY_RESULT flushed(Reg *r, WK_EARLY_RESULT result, int changed)
{
    if (result == WK_EARLY_DONE || changed) CHECK(result == WK_EARLY_FAILED || !memcmp(r->disk, r->key, sizeof(r->disk)));
    return result;
}

enum { ON, OFF, AUTOMATIC, RESTORE };
static WK_EARLY_RESULT run(Reg *r, int what, int *changed)
{
    WK_EARLY_OPS o = ops(r);
    WK_EARLY_RESULT result = what == ON || what == AUTOMATIC ? WkEarlyOn(&o, what == AUTOMATIC, changed) :
                                                               WkEarlyOff(&o, what == OFF, changed);
    if (result == WK_EARLY_DONE && (what == ON || what == AUTOMATIC)) CHECK(WkEarlyApplied(&o) == 1);
    return flushed(r, result, *changed);
}

static int early(Reg *r)
{
    WK_EARLY_OPS o = ops(r);
    return WkEarlyApplied(&o) == 1 && !find(r, 0, "Tag") && r->key[0].count == 3;
}

/* The record holds nothing, or the user's off alone. */
static int record(Reg *r, int off) { return off ? r->key[1].count == 1 && find(r, 1, "UserOff") : !r->key[1].count; }

/* chosen: a start the kit's own call leaves alone. */
static const struct { unsigned long start; const char *group; unsigned long tag; int chosen; } earlier[] = {
    { 3, NULL, 0, 0 }, { 1, NULL, 0, 0 }, { 2, NULL, 0, 1 }, { 3, "Base", 0, 1 }, { 1, "Extended Base", 7, 1 },
    { 3, "Keyboard Port", 0, 1 }, { 3, "", 0, 1 }, { 3, "Keyboard Port", 2, 1 },
    { 3, "keyboard port", 0, 1 }, { 1, "KEYBOARD PORT", 5, 1 }, { 3, NULL, 4, 1 }, { 1, "Keyboard Port", 0, 0 },
};
#define EARLIER (sizeof(earlier) / sizeof(earlier[0]))
static int back(Reg *r, unsigned i) { return isService(r, earlier[i].start, earlier[i].group, earlier[i].tag); }

static void onAndOff(void)
{
    Reg r;
    unsigned i;
    int changed;
    for (i = 0; i < EARLIER; ++i) {
        int already = i == EARLIER - 1;             /* set by hand to the very values */
        fresh(&r, earlier[i].start, earlier[i].group, earlier[i].tag);
        CHECK(run(&r, AUTOMATIC, &changed) == (earlier[i].chosen ? WK_EARLY_KEPT : WK_EARLY_DONE));
        CHECK(changed == !(earlier[i].chosen || already));
        if (earlier[i].chosen) CHECK(back(&r, i) && record(&r, 0));
        CHECK(run(&r, ON, &changed) == WK_EARLY_DONE && early(&r));
        CHECK(run(&r, ON, &changed) == WK_EARLY_DONE && !changed && early(&r));
        CHECK(run(&r, AUTOMATIC, &changed) == WK_EARLY_DONE && !changed && early(&r));
        /* off: exactly what was there, and it stays through the kit's calls. */
        CHECK(run(&r, OFF, &changed) == (already ? WK_EARLY_KEPT : WK_EARLY_DONE) && changed == !already);
        CHECK(back(&r, i) && record(&r, 1));
        CHECK(run(&r, OFF, &changed) == (already ? WK_EARLY_KEPT : WK_EARLY_DONE) && !changed && back(&r, i));
        CHECK(run(&r, AUTOMATIC, &changed) == WK_EARLY_USER_OFF && !changed && back(&r, i) && record(&r, 1));
        /* on forgets it, and the kit's removal leaves nothing. */
        CHECK(run(&r, ON, &changed) == WK_EARLY_DONE && early(&r) && !find(&r, 1, "UserOff"));
        CHECK(run(&r, RESTORE, &changed) == (already ? WK_EARLY_KEPT : WK_EARLY_DONE));
        CHECK(back(&r, i) && record(&r, 0));
        /* The user's off stays with a service that outlives the kit. */
        run(&r, OFF, &changed);
        run(&r, RESTORE, &changed);
        CHECK(back(&r, i) && record(&r, 1));
    }
}

/* USB boot as rdc-usb-windows turns it on and off: it keeps what it finds
 * and puts back exactly that. */
typedef struct { int on; Key before; } Usb;
static void usbOn(Reg *r, Usb *u)
{
    u->on = 1;
    u->before = r->key[0];
    regSetNumber(r, 0, "Start", 0);
    regSetText(r, 0, "Group", "SCSI miniport");
    regSetNumber(r, 0, "BootDiskWaitMs", 25000);
}
static void usbOff(Reg *r, Usb *u) { u->on = 0; r->key[0] = u->before; }
static int usbValues(Reg *r)
{
    Value *w = find(r, 0, "BootDiskWaitMs"), *s = find(r, 0, "Start"), *g = find(r, 0, "Group");
    return w && w->value == 25000 && s && s->value == 0 && g && !strcmp(g->text, "SCSI miniport");
}

/* Every order of six steps: on, off, the kit's call, its removal, USB boot on, USB boot off. */
static void usbBoot(void)
{
    unsigned plan;
    for (plan = 0; plan < 46656; ++plan) {
        static const WK_EARLY_RESULT done = WK_EARLY_DONE;
        Reg r, was;
        Usb u = { 0 };
        unsigned rest = plan;
        int step, wanted = 0, off = 0, ok = 1, changed;
        fresh(&r, 3, NULL, 0);
        for (step = 0; step < 6; ++step, rest /= 6) {
            int act = rest % 6;
            if (act == 4) { if (!u.on) usbOn(&r, &u); }
            else if (act == 5) { if (u.on) usbOff(&r, &u); }
            else {
                WK_EARLY_RESULT result;
                was = r;
                result = run(&r, act, &changed);
                if (u.on) ok &= result == WK_EARLY_HELD && !changed && !memcmp(&was, &r, sizeof(r));
                else {
                    ok &= result == (act == AUTOMATIC && off ? WK_EARLY_USER_OFF : done);
                    if (act == ON || (act == AUTOMATIC && !off)) { wanted = 1; off = 0; }
                    else if (act != AUTOMATIC) { wanted = 0; off |= act == OFF; }
                }
            }
            ok &= u.on ? usbValues(&r) : wanted ? early(&r) : isService(&r, 3, NULL, 0);
        }
        CHECK(ok);
        if (!ok) { printf("  plan %u\n", plan); break; }
    }
}

static void refused(void)
{
    static const int all[] = { ON, AUTOMATIC, OFF, RESTORE };
    Reg r;
    int changed, i;
    for (i = 0; i < 4; ++i) {
        memset(&r, 0, sizeof(r));
        r.list = LIST40;
        CHECK(run(&r, all[i], &changed) == WK_EARLY_NO_HOST && !r.key[0].count && !r.key[1].count);
        fresh(&r, 3, NULL, 0);
        r.badRead = 1;
        CHECK(run(&r, all[i], &changed) == WK_EARLY_FAILED && isService(&r, 3, NULL, 0) && !r.key[1].count);
        if (i > 1) continue;
        fresh(&r, 4, NULL, 0);
        CHECK(run(&r, all[i], &changed) == WK_EARLY_DISABLED && isService(&r, 4, NULL, 0) && !r.key[1].count);
        fresh(&r, 3, NULL, 0);
        r.list = NULL;
        CHECK(run(&r, all[i], &changed) == WK_EARLY_FAILED && isService(&r, 3, NULL, 0) && !r.key[1].count);
        r.host = 0;                                 /* an earlier host, or one that cannot be read */
        CHECK(run(&r, all[i], &changed) == WK_EARLY_OLD_HOST && isService(&r, 3, NULL, 0) && !r.key[1].count);
        r.host = -1;
        CHECK(run(&r, all[i], &changed) == WK_EARLY_FAILED && isService(&r, 3, NULL, 0) && !r.key[1].count);
        r.host = 1;
        r.list = "Keyboard Class\0Keyboard Port\0Pointer Class\0";
        CHECK(run(&r, all[i], &changed) == WK_EARLY_NO_ORDER && isService(&r, 3, NULL, 0) && !r.key[1].count);
        fresh(&r, 3, NULL, 0);
        regSetNumber(&r, 0, "Group", 5);            /* of another type: it could not be put back */
        CHECK(run(&r, all[i], &changed) == WK_EARLY_KEPT && find(&r, 0, "Start")->value == 3 && !r.key[1].count);
        fresh(&r, 3, NULL, 0);
        regSetText(&r, 0, "Tag", "5");
        CHECK(run(&r, all[i], &changed) == WK_EARLY_KEPT && find(&r, 0, "Start")->value == 3 && !r.key[1].count);
    }
    fresh(&r, 2, NULL, 0);                          /* nothing to set: the host is not asked */
    r.host = 0;
    CHECK(run(&r, AUTOMATIC, &changed) == WK_EARLY_KEPT && run(&r, OFF, &changed) == WK_EARLY_DONE &&
          run(&r, AUTOMATIC, &changed) == WK_EARLY_USER_OFF);
    CHECK(WkEarlyOrder(LIST40) && WkEarlyOrder(LIST31));
    CHECK(WkEarlyOrder("KEYBOARD PORT\0pointer class\0keyboard class\0"));
    CHECK(!WkEarlyOrder("Pointer Class\0Keyboard Port\0Keyboard Class\0"));
    CHECK(!WkEarlyOrder("Keyboard Port\0Keyboard Class\0") && !WkEarlyOrder("Keyboard Port\0Pointer Class\0"));
    CHECK(!WkEarlyOrder("Pointer Class\0Keyboard Class\0") && !WkEarlyOrder("\0"));
}

/* Changed by hand after the kit set it: the kit's later calls leave it, off
 * keeps it and puts the rest back, on sets it again. */
static void changedSince(void)
{
    static const struct { const char *name; int number; unsigned long value; const char *text; } hand[] = {
        { "Start", 1, 3, NULL }, { "Start", 1, 2, NULL }, { "Group", 0, 0, "Pointer Port" }, { "Tag", 1, 9, NULL },
        { "Group", 1, 5, NULL }, { "Tag", 0, 0, "x" }, { "Start", 1, 4, NULL },
    };
    Reg r, was;
    unsigned i;
    int changed;
    for (i = 0; i < sizeof(hand) / sizeof(hand[0]); ++i) {
        Value *v;
        int disabled = hand[i].value == 4;
        fresh(&r, 3, NULL, 0);
        run(&r, AUTOMATIC, &changed);
        if (hand[i].number) regSetNumber(&r, 0, hand[i].name, hand[i].value);
        else regSetText(&r, 0, hand[i].name, hand[i].text);
        was = r;
        CHECK(run(&r, AUTOMATIC, &changed) == (disabled ? WK_EARLY_DISABLED : WK_EARLY_KEPT) && !changed &&
              !memcmp(was.key, r.key, sizeof(r.key)));
        CHECK(run(&r, OFF, &changed) == (i == 0 ? WK_EARLY_DONE : WK_EARLY_KEPT) && record(&r, 1));
        v = find(&r, 0, hand[i].name);
        CHECK(v && v->number == hand[i].number && (v->number ? v->value == hand[i].value : !strcmp(v->text, hand[i].text)));
        if (strcmp(hand[i].name, "Start")) CHECK(find(&r, 0, "Start")->value == 3);
        if (strcmp(hand[i].name, "Group")) CHECK(!find(&r, 0, "Group"));
        r = was;
        if (i == 4 || i == 5) CHECK(run(&r, ON, &changed) == WK_EARLY_KEPT && !memcmp(was.key, r.key, sizeof(r.key)));
        else if (!disabled) {
            /* on takes their value over and off gives it back; a stopped on is seen and finished. */
            unsigned long start = i == 1 ? 2 : 3, tag = i == 3 ? 9 : 0;
            const char *group = i == 2 ? "Pointer Port" : NULL;
            int stop;
            CHECK(run(&r, ON, &changed) == WK_EARLY_DONE && changed && early(&r) &&
                  run(&r, OFF, &changed) == WK_EARLY_DONE && isService(&r, start, group, tag));
            for (stop = 1; stop < 60; ++stop) {
                WK_EARLY_OPS o = ops(&r);
                r = was;
                r.stopAt = stop;
                r.writes = 0;
                run(&r, ON, &changed);
                if (r.writes < stop) break;
                r.stopAt = 0;
                CHECK(WkEarlyUnfinished(&o) == 1 || early(&r) || !memcmp(was.key, r.key, sizeof(r.key)) ||
                      isService(&r, start, group, tag));
                if (stop & 1) CHECK(run(&r, ON, &changed) == WK_EARLY_DONE && early(&r));
                CHECK(run(&r, OFF, &changed) != WK_EARLY_FAILED && isService(&r, start, group, tag));
            }
            CHECK(stop > 8 && stop < 60);
        }
    }
    fresh(&r, 3, NULL, 0);                          /* put back by hand, value by value */
    run(&r, AUTOMATIC, &changed);
    regSetNumber(&r, 0, "Start", 3);
    regRemove(&r, 0, "Group");
    CHECK(run(&r, AUTOMATIC, &changed) == WK_EARLY_KEPT && !changed && isService(&r, 3, NULL, 0));
    fresh(&r, 3, "Base", 0);                        /* another spelling is a change too */
    run(&r, ON, &changed);
    regSetText(&r, 0, "Group", "KEYBOARD PORT");
    CHECK(run(&r, OFF, &changed) == WK_EARLY_KEPT && isService(&r, 3, "KEYBOARD PORT", 0));
}

/* No State: what a stopped run left of the earlier values says nothing. */
static int settled(Reg *r, int off) { return !find(r, 1, "State") && !find(r, 1, "UserOff") == !off; }

/* Stopped at each write, then the very next call of any kind: it ends as if
 * the stopped one had not been, or had ended. */
static void stopped(void)
{
    unsigned i;
    int stop, first, next, changed;
    for (i = 0; i < EARLIER; ++i) for (first = 0; first < 4; ++first) for (next = 0; next < 4; ++next)
        for (stop = 1; stop < 60; ++stop) {
            Reg r;
            Value *start;
            WK_EARLY_RESULT result;
            int off = first == OFF || first == RESTORE, marked;
            fresh(&r, earlier[i].start, earlier[i].group, earlier[i].tag);
            if (off) run(&r, ON, &changed);
            r.stopAt = stop;
            r.writes = 0;
            result = run(&r, first, &changed);
            if (r.writes < stop) break;             /* the run ended before this stop */
            CHECK(result == WK_EARLY_FAILED);
            r.stopAt = 0;
            {   /* what shows it does not call it finished unless it is as before or as asked */
                WK_EARLY_OPS o = ops(&r);
                CHECK(WkEarlyUnfinished(&o) || early(&r) || back(&r, i));
            }
            start = find(&r, 0, "Start");
            CHECK(start && (start->value == 1 || start->value == earlier[i].start));
            if (earlier[i].start != 1 && start->value == 1) CHECK(early(&r));
            marked = find(&r, 1, "UserOff") != NULL;
            result = run(&r, next, &changed);
            if (next == ON) CHECK(result == WK_EARLY_DONE && early(&r) && !find(&r, 1, "UserOff"));
            else if (next == AUTOMATIC && marked) CHECK(result == WK_EARLY_USER_OFF && back(&r, i) && settled(&r, 1));
            else if (next == AUTOMATIC) {
                /* A stopped on is finished. After a stopped restore the start is what it was, or
                 * set anew where the kit may. */
                CHECK(early(&r) ? result == WK_EARLY_DONE : result == WK_EARLY_KEPT && back(&r, i) && settled(&r, 0));
                if (!earlier[i].chosen) CHECK(early(&r));
            } else CHECK(back(&r, i) && settled(&r, marked || next == OFF));
            if (early(&r) && find(&r, 1, "State")) run(&r, OFF, &changed);
            CHECK(back(&r, i));
        }
}

/* A refused on leaves a stopped off as it stands, and the next off ends it. */
static void refusedAfterStop(void)
{
    static const WK_EARLY_RESULT want[] = { WK_EARLY_DISABLED, WK_EARLY_KEPT, WK_EARLY_OLD_HOST, WK_EARLY_NO_ORDER };
    int stop, why, user, changed;
    for (user = 0; user < 2; ++user) for (why = 0; why < 4; ++why) for (stop = 1; ; ++stop) {
        Reg r;
        Key kept[2];
        fresh(&r, 3, "Base", 7);
        run(&r, ON, &changed);
        r.stopAt = stop;
        r.writes = 0;
        run(&r, user ? OFF : RESTORE, &changed);
        if (r.writes < stop) { CHECK(stop > 5); break; }
        r.stopAt = 0;
        if (why == 0) regSetNumber(&r, 0, "Start", 4);
        if (why == 1) regSetText(&r, 0, "Tag", "5");
        if (why == 2) r.host = 0;
        if (why == 3) r.list = "Keyboard Class\0Keyboard Port\0Pointer Class\0";
        memcpy(kept, r.key, sizeof(kept));
        CHECK(run(&r, ON, &changed) == want[why] && !changed && !memcmp(kept, r.key, sizeof(kept)));
        if (why > 1) CHECK(run(&r, OFF, &changed) == WK_EARLY_DONE && isService(&r, 3, "Base", 7) && settled(&r, 1));
    }
}

/* A choice made by hand after a stopped on is a choice all the same. */
static void chosenAfterStop(void)
{
    int stop, changed;
    for (stop = 1; stop < 12; ++stop) {
        Reg r;
        fresh(&r, 3, NULL, 0);
        r.stopAt = stop;
        run(&r, AUTOMATIC, &changed);
        if (r.writes < stop) break;
        r.stopAt = 0;
        regSetNumber(&r, 0, "Start", 2);
        CHECK(run(&r, AUTOMATIC, &changed) == WK_EARLY_KEPT && !changed && find(&r, 0, "Start")->value == 2);
    }
    /* Everything written but the State that says so, then one value changed or put back by hand. */
    for (stop = 0; stop < 7; ++stop) {
        Reg r, was;
        WK_EARLY_OPS o;
        fresh(&r, 3, "Base", 4);
        run(&r, ON, &changed);
        regSetNumber(&r, 1, "State", WK_EARLY_SETTING);
        o = ops(&r);
        CHECK(WkEarlyUnfinished(&o) == 1);
        if (stop == 0) regSetText(&r, 0, "Group", "Base");
        else if (stop == 1) regRemove(&r, 0, "Group");
        else if (stop == 2) regSetNumber(&r, 0, "Tag", 4);
        else if (stop == 3) { regSetNumber(&r, 0, "Start", 3); regSetNumber(&r, 0, "Tag", 4); }
        else if (stop == 4) regSetNumber(&r, 0, "Tag", 5);
        else if (stop == 6) { regSetNumber(&r, 0, "Start", 3); regSetText(&r, 0, "Group", "Base"); regSetNumber(&r, 0, "Tag", 5); }
        else regSetNumber(&r, 0, "Start", 3);       /* as if stopped before Start: finished */
        was = r;
        CHECK(run(&r, AUTOMATIC, &changed) == (stop == 5 ? WK_EARLY_DONE : WK_EARLY_KEPT) && changed == (stop == 5));
        CHECK(stop == 5 ? early(&r) && !WkEarlyUnfinished(&o) : !memcmp(was.key, r.key, sizeof(r.key)));
    }
    /* Stopped before anything was written, then Start 1 by hand. */
    for (stop = 0; stop < 10; ++stop) {
        Reg r;
        int what = stop & 1 ? OFF : RESTORE;
        fresh(&r, 3, NULL, 0);
        r.stopAt = 5;
        r.writes = 0;
        run(&r, ON, &changed);
        r.stopAt = 0;
        CHECK(find(&r, 1, "State")->value == WK_EARLY_SETTING && isService(&r, 3, NULL, 0));
        regSetNumber(&r, 0, "Start", 1);
        r.stopAt = stop / 2;
        r.writes = 0;
        if (stop > 1) run(&r, what, &changed);
        r.stopAt = 0;
        CHECK(run(&r, what, &changed) != WK_EARLY_FAILED && !changed && isService(&r, 1, NULL, 0) && !find(&r, 1, "State"));
    }
    /* Stopped before the Tag went, then the group by hand, from 14 on Start 1 too: off and restore leave
     * them, stopped again anywhere. */
    for (stop = 0; stop < 28; ++stop) {
        Reg r;
        int what = stop & 1 ? OFF : RESTORE;
        fresh(&r, 3, "Base", 4);
        r.stopAt = 5;
        r.writes = 0;
        run(&r, ON, &changed);
        r.stopAt = 0;
        CHECK(find(&r, 1, "State")->value == WK_EARLY_SETTING && find(&r, 0, "Tag"));
        regSetText(&r, 0, "Group", WK_EARLY_GROUP);
        if (stop >= 14) regSetNumber(&r, 0, "Start", 1);
        r.stopAt = stop % 14 / 2;
        r.writes = 0;
        if (r.stopAt) run(&r, what, &changed);
        r.stopAt = 0;
        CHECK(run(&r, what, &changed) != WK_EARLY_FAILED && !changed && isService(&r, stop < 14 ? 3 : 1, WK_EARLY_GROUP, 4) &&
              !find(&r, 1, "State"));
    }
}

/* Start written by another program in the middle: not called done, and the next call sees a change by hand. */
static void between(void)
{
    Reg r;
    int changed;
    fresh(&r, 3, NULL, 0);
    r.other = 1;
    CHECK(run(&r, AUTOMATIC, &changed) == WK_EARLY_FAILED);
    r.other = 0;
    CHECK(run(&r, AUTOMATIC, &changed) == WK_EARLY_KEPT && run(&r, ON, &changed) == WK_EARLY_DONE && early(&r));
    CHECK(run(&r, OFF, &changed) == WK_EARLY_DONE && isService(&r, 3, NULL, 0));
}

/* A record whose earlier group or tag is of another type is not used. */
static void spoiled(void)
{
    static const int all[] = { OFF, RESTORE, AUTOMATIC };
    unsigned i;
    int which, changed;
    for (which = 0; which < 4; ++which) for (i = 0; i < 3; ++i) {
        Reg r;
        fresh(&r, 3, "Base", 4);
        run(&r, ON, &changed);
        if (which == 3 && i < 2) continue;          /* off writes a new mark, restore does not need it */
        if (which == 1) regSetText(&r, 1, "PreviousTag", "4");
        else if (!which) regSetNumber(&r, 1, "PreviousGroup", 4);
        else regSetText(&r, 1, which == 2 ? "State" : "UserOff", "2");
        if (which < 2 && i == 2) regSetNumber(&r, 1, "State", WK_EARLY_SETTING);
        CHECK(run(&r, all[i], &changed) == WK_EARLY_FAILED && !changed && !strcmp(find(&r, 0, "Group")->text, WK_EARLY_GROUP));
    }
}

int main(void)
{
    onAndOff();
    usbBoot();
    refused();
    changedSince();
    stopped();
    refusedAfterStop();
    chosenAfterStop();
    spoiled();
    between();
    printf("hostearly_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
