/* Host test of the driver host's callback rundown and detach barrier
 * (src/host/hrundown.c, design record 0003), with threads of the build host
 * standing in for processors: notifications against unregistrations, an
 * unregistration from inside its own routine, many notifications running at
 * once, the last owner freeing, a notification without pool, an
 * unregistration while pool fails, and the detach barrier against a walker
 * in fixed interleavings, with two broken barriers that must be caught;
 * unregistrations of one registration twice, and of one freed already, in
 * fixed interleavings. Freed blocks are kept, painted, to the end, so that
 * a write into one is found.
 * Flags shared between threads are C11 atomics; the list itself is reached
 * only under the ops' lock.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../host/hrundown.h"

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static pthread_mutex_t big = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t counters = PTHREAD_MUTEX_INITIALIZER;
static long allocs, frees;             /* under counters */
static long failIn;                    /* under counters: the failIn-th allocation from now fails */
static atomic_int failAll;             /* every allocation fails */

static void lock(void) { pthread_mutex_lock(&big); }
static void unlock(void) { pthread_mutex_unlock(&big); }
/* Each block has a header; a freed one is painted 0xdd whole and kept on
 * a list (under counters) until scanned. */
typedef union BLOCK { struct { union BLOCK *Next; size_t Bytes; } h; max_align_t align; } BLOCK;
static BLOCK *quarantine;
static void *alloc(unsigned bytes)
{
    BLOCK *b;
    pthread_mutex_lock(&counters);
    if (atomic_load(&failAll) || (failIn > 0 && !--failIn)) { pthread_mutex_unlock(&counters); return NULL; }
    ++allocs;
    pthread_mutex_unlock(&counters);
    b = malloc(sizeof(BLOCK) + bytes);
    b->h.Bytes = bytes;
    memset(b + 1, 0xcd, bytes);        /* a field left unset shows */
    return b + 1;
}
static void release(void *p)
{
    BLOCK *b = (BLOCK *)p - 1;
    memset(p, 0xdd, b->h.Bytes);       /* a use after free reads this */
    pthread_mutex_lock(&counters);
    ++frees;
    b->h.Next = quarantine;
    quarantine = b;
    pthread_mutex_unlock(&counters);
}
/* How many freed blocks were written after their freeing; each is painted
 * again. With give, the blocks are given back. */
static int scanFreed(int give)
{
    BLOCK *b, *next;
    int bad = 0;
    pthread_mutex_lock(&counters);
    for (b = quarantine; b; b = next) {
        unsigned char *q = (unsigned char *)(b + 1);
        size_t i;
        next = b->h.Next;
        for (i = 0; i < b->h.Bytes; ++i) if (q[i] != 0xdd) break;
        if (i < b->h.Bytes) { ++bad; memset(q, 0xdd, b->h.Bytes); }
        if (give) free(b);
    }
    if (give) quarantine = NULL;
    pthread_mutex_unlock(&counters);
    return bad;
}
static long freed(void)
{
    long n;
    pthread_mutex_lock(&counters);
    n = frees;
    pthread_mutex_unlock(&counters);
    return n;
}
static void failAt(long n)
{
    pthread_mutex_lock(&counters);
    failIn = n;
    pthread_mutex_unlock(&counters);
}
static void *self(void) { return (void *)(size_t)pthread_self(); }

typedef struct { pthread_mutex_t m; pthread_cond_t c; int set; } WAITER;
static void *newWaiter(void)
{
    WAITER *w = alloc(sizeof(*w));
    if (!w) return NULL;
    pthread_mutex_init(&w->m, NULL);
    pthread_cond_init(&w->c, NULL);
    w->set = 0;
    return w;
}
static void waitFor(void *p)
{
    WAITER *w = p;
    pthread_mutex_lock(&w->m);
    while (!w->set) pthread_cond_wait(&w->c, &w->m);
    pthread_mutex_unlock(&w->m);
}
static void signalIt(void *p)
{
    WAITER *w = p;
    pthread_mutex_lock(&w->m);
    w->set = 1;
    pthread_cond_signal(&w->c);
    pthread_mutex_unlock(&w->m);
}
static void freeWaiter(void *p)
{
    WAITER *w = p;
    pthread_mutex_destroy(&w->m);
    pthread_cond_destroy(&w->c);
    release(w);
}
static void invoke(void *function, void *context, void *a1, void *a2)
{
    ((void (*)(void *, void *, void *))function)(context, a1, a2);
}
static const WH_RD_OPS ops = { lock, unlock, alloc, release, self, newWaiter, waitFor, signalIt, freeWaiter, invoke };
static WH_RD_LIST *inList(void *cookie, const WH_RD_REG *reg) { return WhRdHolds(cookie, reg) ? cookie : NULL; }

static void sleepMs(int ms)
{
    struct timespec t;
    t.tv_sec = ms / 1000;
    t.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&t, NULL);
}
static void waitUntil(atomic_int *flag, int value)
{
    while (atomic_load(flag) < value) sleepMs(1);
}

/* ---------------------------------------------------------------- basics */

static atomic_long calls[4];
static void count(void *context, void *a1, void *a2) { (void)a1; (void)a2; atomic_fetch_add(&calls[(size_t)context], 1); }

static void testBasics(void)
{
    WH_RD_LIST list = { NULL };
    WH_RD_REG *a = WhRdRegister(&ops, &list, 1, (void *)count, (void *)0);
    WH_RD_REG *b = WhRdRegister(&ops, &list, 1, (void *)count, (void *)1);
    WH_RD_LIST single = { NULL };
    long before;
    CHECK(a && b);
    CHECK(WhRdNotify(&ops, &list, NULL, NULL) == 0);
    CHECK(atomic_load(&calls[0]) == 1 && atomic_load(&calls[1]) == 1);
    CHECK(WhRdUnregister(&ops, inList, &list, a) == 0);
    WhRdNotify(&ops, &list, NULL, NULL);
    CHECK(atomic_load(&calls[0]) == 1 && atomic_load(&calls[1]) == 2);
    WhRdUnregister(&ops, inList, &list, b);
    CHECK(list.Head == NULL);
    /* An object that allows one registration refuses a second, freeing
     * what it made for it. */
    a = WhRdRegister(&ops, &single, 0, (void *)count, (void *)2);
    before = freed();
    CHECK(a && !WhRdRegister(&ops, &single, 0, (void *)count, (void *)2));
    CHECK(freed() - before == 2);
    WhRdUnregister(&ops, inList, &single, a);
    /* A registration whose event cannot be made is refused whole: no
     * registration is made without the means to wait for it. */
    before = freed();
    failAt(2);
    CHECK(!WhRdRegister(&ops, &list, 1, (void *)count, (void *)2));
    CHECK(freed() - before == 1 && list.Head == NULL);
    failAt(1);
    CHECK(!WhRdRegister(&ops, &list, 1, (void *)count, (void *)2));
    CHECK(list.Head == NULL);
    failAt(0);
}

/* ---------------------------------------- unregistration from inside its routine */

static WH_RD_LIST selfList;
static WH_RD_REG *selfReg;
static long selfCalls;                 /* one thread only */
static int selfReturned;
static void unregisterMyself(void *context, void *a1, void *a2)
{
    (void)context; (void)a1; (void)a2;
    ++selfCalls;
    selfReturned = WhRdUnregister(&ops, inList, &selfList, selfReg);   /* must not wait for itself */
}

static void testSelf(void)
{
    selfReg = WhRdRegister(&ops, &selfList, 1, (void *)unregisterMyself, NULL);
    WhRdNotify(&ops, &selfList, NULL, NULL);
    CHECK(selfReturned == 1);          /* it knew it ran inside its own routine */
    CHECK(selfCalls == 1);
    CHECK(selfList.Head == NULL);      /* the notification, last out, took it out and freed it */
    WhRdNotify(&ops, &selfList, NULL, NULL);
    CHECK(selfCalls == 1);             /* not called again */
}

/* ------------------------------------------- many notifications running at once */

#define MANY 24                        /* well past any fixed table */
static WH_RD_LIST manyList;
static WH_RD_REG *manyReg;
static atomic_int inside, released, manySelf = -1;
static void manyRoutine(void *context, void *a1, void *a2)
{
    long index = (long)(size_t)a1;
    (void)context; (void)a2;
    atomic_fetch_add(&inside, 1);
    waitUntil(&released, 1);
    if (index == MANY - 1) atomic_store(&manySelf, WhRdUnregister(&ops, inList, &manyList, manyReg));
}
static void *manyThread(void *argument)
{
    WhRdNotify(&ops, &manyList, argument, NULL);
    return NULL;
}

static void testMany(void)
{
    pthread_t t[MANY];
    long i, before = freed(), active;
    manyReg = WhRdRegister(&ops, &manyList, 1, (void *)manyRoutine, NULL);
    for (i = 0; i < MANY; ++i) pthread_create(&t[i], NULL, manyThread, (void *)(size_t)i);
    waitUntil(&inside, MANY);
    lock();
    active = manyReg->Active;
    unlock();
    CHECK(active == MANY);
    atomic_store(&released, 1);
    for (i = 0; i < MANY; ++i) pthread_join(t[i], NULL);
    CHECK(atomic_load(&manySelf) == 1); /* the last of 24 notifiers was recognised */
    CHECK(manyList.Head == NULL);
    /* Each notification's record, the registration and its event were
     * freed once each. */
    CHECK(freed() - before == MANY + 2);
}

/* ------------------------------------- notifications against an unregistration */

static WH_RD_LIST raceList;
static atomic_int stop, unregistered, lateCall;
static void raceRoutine(void *context, void *a1, void *a2)
{
    (void)context; (void)a1; (void)a2;
    if (atomic_load(&unregistered)) atomic_store(&lateCall, 1);   /* called after its unregistration returned */
    sleepMs(1);
}
static void *raceNotifier(void *argument)
{
    (void)argument;
    while (!atomic_load(&stop)) WhRdNotify(&ops, &raceList, NULL, NULL);
    return NULL;
}

static void testRace(void)
{
    pthread_t t[4];
    int round, i;
    for (round = 0; round < 200; ++round) {
        WH_RD_REG *reg = WhRdRegister(&ops, &raceList, 1, (void *)raceRoutine, NULL);
        atomic_store(&stop, 0);
        atomic_store(&unregistered, 0);
        for (i = 0; i < 4; ++i) pthread_create(&t[i], NULL, raceNotifier, NULL);
        sleepMs(round % 3);
        CHECK(WhRdUnregister(&ops, inList, &raceList, reg) == 0);
        atomic_store(&unregistered, 1);
        sleepMs(2);
        atomic_store(&stop, 1);
        for (i = 0; i < 4; ++i) pthread_join(t[i], NULL);
    }
    CHECK(!atomic_load(&lateCall));
    CHECK(raceList.Head == NULL);
}

/* ------------------------------------------------------- a notification without pool */

static void testNoPool(void)
{
    WH_RD_LIST list = { NULL };
    WH_RD_REG *reg = WhRdRegister(&ops, &list, 1, (void *)count, (void *)3);
    failAt(1);                         /* the notification's record */
    CHECK(WhRdNotify(&ops, &list, NULL, NULL) == 1);   /* skipped, said so */
    CHECK(atomic_load(&calls[3]) == 0);
    CHECK(WhRdNotify(&ops, &list, NULL, NULL) == 0 && atomic_load(&calls[3]) == 1);
    WhRdUnregister(&ops, inList, &list, reg);
}

/* ------------------------------- an unregistration from outside while pool fails */

/* A notification is held inside the routine; another thread unregisters
 * while every allocation fails. The unregistration must still wait for the
 * routine to return, and nothing may be lost or freed twice. */
static WH_RD_LIST dryList;
static atomic_int dryInside, dryGo, dryFinished, dryReturned, dryFinishedAtReturn, dryResult = -1;
static WH_RD_REG *dryReg;
static void dryRoutine(void *context, void *a1, void *a2)
{
    (void)context; (void)a1; (void)a2;
    atomic_store(&dryInside, 1);
    waitUntil(&dryGo, 1);
    sleepMs(5);
    atomic_store(&dryFinished, 1);
}
static void *dryNotifier(void *argument) { (void)argument; WhRdNotify(&ops, &dryList, NULL, NULL); return NULL; }
static void *dryUnregister(void *argument)
{
    (void)argument;
    atomic_store(&dryResult, WhRdUnregister(&ops, inList, &dryList, dryReg));
    atomic_store(&dryFinishedAtReturn, atomic_load(&dryFinished));
    atomic_store(&dryReturned, 1);
    return NULL;
}

static void testUnregisterWithoutPool(void)
{
    pthread_t n, u;
    long before;
    dryReg = WhRdRegister(&ops, &dryList, 1, (void *)dryRoutine, NULL);
    pthread_create(&n, NULL, dryNotifier, NULL);
    waitUntil(&dryInside, 1);
    atomic_store(&failAll, 1);
    before = freed();
    pthread_create(&u, NULL, dryUnregister, NULL);
    sleepMs(50);
    CHECK(!atomic_load(&dryReturned)); /* waiting, though no pool could be had */
    atomic_store(&dryGo, 1);
    pthread_join(u, NULL);
    pthread_join(n, NULL);
    atomic_store(&failAll, 0);
    CHECK(atomic_load(&dryResult) == 0);
    CHECK(atomic_load(&dryFinishedAtReturn)); /* returned only after the routine did */
    CHECK(dryList.Head == NULL);
    CHECK(freed() - before == 3);      /* the notification's record, the registration, its event */
}

/* --------------------------------- one registration unregistered twice, or freed */

/* Two unregistrations of one registration are the caller's error, as on
 * Windows; the host must still fail safe: the second is refused without
 * touching freed memory, never waits and frees nothing. */
static WH_RD_LIST twiceList;
static WH_RD_REG *twiceReg;
static atomic_int twiceInside, twiceGo, twiceSelf = 9, twiceFinished, twiceOuter = 9, twiceOuterAfter, twiceSecond = 9;
static int waitingOf(WH_RD_REG *reg)
{
    int w;
    lock();
    w = WhRdHolds(&twiceList, reg) && reg->Waiting;
    unlock();
    return w;
}
/* A: the routine unregisters itself only once an unregistration from
 * another thread waits for it. */
static void lateSelfRoutine(void *context, void *a1, void *a2)
{
    (void)context; (void)a1; (void)a2;
    atomic_store(&twiceInside, 1);
    while (!waitingOf(twiceReg)) sleepMs(1);
    atomic_store(&twiceSelf, WhRdUnregister(&ops, inList, &twiceList, twiceReg));
    sleepMs(5);
    atomic_store(&twiceFinished, 1);
}
/* C: the routine is held until let go. */
static void heldRoutine(void *context, void *a1, void *a2)
{
    (void)context; (void)a1; (void)a2;
    atomic_store(&twiceInside, 1);
    waitUntil(&twiceGo, 1);
    sleepMs(5);
    atomic_store(&twiceFinished, 1);
}
/* B: the routine unregisters itself and the notification frees it. */
static void selfRoutine(void *context, void *a1, void *a2)
{
    (void)context; (void)a1; (void)a2;
    atomic_store(&twiceSelf, WhRdUnregister(&ops, inList, &twiceList, twiceReg));
}
static void *twiceNotifier(void *argument) { (void)argument; WhRdNotify(&ops, &twiceList, NULL, NULL); return NULL; }
static void *twiceOuterThread(void *argument)
{
    (void)argument;
    atomic_store(&twiceOuter, WhRdUnregister(&ops, inList, &twiceList, twiceReg));
    atomic_store(&twiceOuterAfter, atomic_load(&twiceFinished));
    return NULL;
}
static void twiceReset(void *routine)
{
    atomic_store(&twiceInside, 0);
    atomic_store(&twiceGo, 0);
    atomic_store(&twiceSelf, 9);
    atomic_store(&twiceFinished, 0);
    atomic_store(&twiceOuter, 9);
    atomic_store(&twiceOuterAfter, 0);
    atomic_store(&twiceSecond, 9);
    twiceReg = WhRdRegister(&ops, &twiceList, 1, routine, NULL);
}

/* The old order, kept here to show that the test sees it: the list is
 * searched in one hold of the lock and the registration marked in another. */
static void staleUnregister(WH_RD_LIST *list, WH_RD_REG *reg, void (*between)(void))
{
    int found;
    lock();
    found = WhRdHolds(list, reg);
    unlock();
    between();
    if (found) { lock(); reg->Gone = 1; unlock(); }
}
static void notifyTwice(void) { WhRdNotify(&ops, &twiceList, NULL, NULL); }

static void testTwice(void)
{
    pthread_t n, u;
    int round;
    CHECK(scanFreed(0) == 0);
    for (round = 0; round < 10; ++round) {
        /* A: from outside first, then from inside: the inner one is refused,
         * the outer one waits for the routine and frees. */
        twiceReset((void *)lateSelfRoutine);
        pthread_create(&n, NULL, twiceNotifier, NULL);
        waitUntil(&twiceInside, 1);
        pthread_create(&u, NULL, twiceOuterThread, NULL);
        pthread_join(n, NULL);
        pthread_join(u, NULL);
        CHECK(atomic_load(&twiceSelf) == -1);
        CHECK(atomic_load(&twiceOuter) == 0 && atomic_load(&twiceOuterAfter));
        CHECK(twiceList.Head == NULL);

        /* B: from inside, the notification frees it; an unregistration of
         * the freed handle afterwards is refused and writes nothing. */
        twiceReset((void *)selfRoutine);
        WhRdNotify(&ops, &twiceList, NULL, NULL);
        CHECK(atomic_load(&twiceSelf) == 1 && twiceList.Head == NULL);
        CHECK(WhRdUnregister(&ops, inList, &twiceList, twiceReg) == -1);

        /* C: two from outside while the routine runs: the first waits, the
         * second is refused at once. */
        twiceReset((void *)heldRoutine);
        pthread_create(&n, NULL, twiceNotifier, NULL);
        waitUntil(&twiceInside, 1);
        pthread_create(&u, NULL, twiceOuterThread, NULL);
        while (!waitingOf(twiceReg)) sleepMs(1);
        atomic_store(&twiceSecond, WhRdUnregister(&ops, inList, &twiceList, twiceReg));
        CHECK(atomic_load(&twiceSecond) == -1 && !atomic_load(&twiceFinished));
        atomic_store(&twiceGo, 1);
        pthread_join(n, NULL);
        pthread_join(u, NULL);
        CHECK(atomic_load(&twiceOuter) == 0 && atomic_load(&twiceOuterAfter));
        CHECK(twiceList.Head == NULL);
        CHECK(scanFreed(0) == 0);      /* no freed block written */
    }
    /* The old order: found, then freed by a self-unregistration and its
     * notification, then marked through the freed pointer; caught. */
    twiceReset((void *)selfRoutine);
    staleUnregister(&twiceList, twiceReg, notifyTwice);
    CHECK(atomic_load(&twiceSelf) == 1);
    CHECK(scanFreed(0) == 1);
}

/* ------------------------------------------------------------ the detach barrier */

/* Two locks, as in the host: the kernel's detach changes the attached
 * pointer under the kernel's own lock (K), while the host's walks read it
 * under the tree lock (T) and go on using what they read until they let T
 * go. A device is freed when its references reach 0 (marked, not given
 * back, so a late reading is defined). The order is fixed by steps:
 *   1. the detacher's first T section has run (the upper device found);
 *   2. inside the kernel's detach, before it changes anything, a walker
 *      takes T, reads the upper device and keeps T;
 *   3. the detach takes the device out under K, and the driver, seeing it
 *      detached, drops its creation reference at once;
 *   4. the detacher goes on (with the barrier it now blocks on T); after it
 *      returns, or after 50 ms if it does not, the walker looks at what it
 *      read and lets T go.
 * With the real barrier the walker never sees a freed device. Without the
 * reference, step 3 frees it; without the second T section, the barrier's
 * own dereference frees it before step 4. */
typedef struct DEVICE { struct DEVICE *Attached; atomic_int Refs; atomic_int Freed; atomic_int Magic; } DEVICE;
static pthread_mutex_t kernelLock = PTHREAD_MUTEX_INITIALIZER, treeLock = PTHREAD_MUTEX_INITIALIZER;
static DEVICE lower, upper;
static atomic_int step, detacherDone, sawFreed;
static void tLock(void) { pthread_mutex_lock(&treeLock); }
static void tUnlock(void) { pthread_mutex_unlock(&treeLock); }
static void *above(void *target) { return ((DEVICE *)target)->Attached; }   /* under T */
static void drop(DEVICE *d) { if (atomic_fetch_sub(&d->Refs, 1) == 1) { atomic_store(&d->Magic, 0); atomic_store(&d->Freed, 1); } }
static void reference(void *device) { atomic_fetch_add(&((DEVICE *)device)->Refs, 1); }
static void dereference(void *device) { drop(device); }
static void detach(void *target)
{
    DEVICE *d;
    atomic_store(&step, 1);
    waitUntil(&step, 2);               /* the walker holds T and has read the upper device */
    pthread_mutex_lock(&kernelLock);
    d = ((DEVICE *)target)->Attached;
    ((DEVICE *)target)->Attached = NULL;
    pthread_mutex_unlock(&kernelLock);
    drop(d);                           /* the driver deletes what it saw detached */
    atomic_store(&step, 3);
}
static const WH_DETACH_OPS dops = { tLock, tUnlock, above, reference, dereference, detach };

/* The two broken barriers. */
static void noReference(const WH_DETACH_OPS *o, void *target)
{
    o->Lock();
    (void)o->Above(target);
    o->Unlock();
    o->Detach(target);
    o->Lock();
    o->Unlock();
}
static void noSecondSection(const WH_DETACH_OPS *o, void *target)
{
    void *a;
    o->Lock();
    a = o->Above(target);
    if (a) o->Reference(a);
    o->Unlock();
    o->Detach(target);
    if (a) o->Dereference(a);
}

typedef void (*BARRIER)(const WH_DETACH_OPS *, void *);
static BARRIER barrier;
static void *walker(void *argument)
{
    DEVICE *d;
    (void)argument;
    waitUntil(&step, 1);
    tLock();
    d = lower.Attached;
    atomic_store(&step, 2);
    waitUntil(&step, 4);
    if (!d || atomic_load(&d->Freed) || atomic_load(&d->Magic) != 0x5a5a) atomic_store(&sawFreed, 1);
    tUnlock();
    return NULL;
}
static void *detacher(void *argument)
{
    (void)argument;
    barrier(&dops, &lower);
    atomic_store(&detacherDone, 1);
    return NULL;
}

/* One interleaving; returns 1 when the walker saw a freed device. */
static int detachRound(BARRIER b)
{
    pthread_t w, d;
    int waited;
    barrier = b;
    atomic_store(&step, 0);
    atomic_store(&detacherDone, 0);
    atomic_store(&sawFreed, 0);
    atomic_store(&upper.Refs, 1);      /* its creation's */
    atomic_store(&upper.Freed, 0);
    atomic_store(&upper.Magic, 0x5a5a);
    upper.Attached = NULL;
    lower.Attached = &upper;
    pthread_create(&w, NULL, walker, NULL);
    pthread_create(&d, NULL, detacher, NULL);
    waitUntil(&step, 3);
    for (waited = 0; waited < 50 && !atomic_load(&detacherDone); ++waited) sleepMs(1);
    atomic_store(&step, 4);
    pthread_join(w, NULL);
    pthread_join(d, NULL);
    CHECK(lower.Attached == NULL && atomic_load(&upper.Freed));   /* every path ends with it freed once */
    CHECK(atomic_load(&upper.Refs) == 0);
    return atomic_load(&sawFreed);
}

static void testDetach(void)
{
    int round;
    atomic_store(&lower.Magic, 0x5a5a);
    for (round = 0; round < 10; ++round) {
        CHECK(!detachRound(WhDetachWithBarrier));
        CHECK(detachRound(noReference));        /* the test catches a barrier without its reference */
        CHECK(detachRound(noSecondSection));    /* and one without its second section */
    }
}

int main(void)
{
    long a, f;
    testBasics();
    testSelf();
    testMany();
    testRace();
    testNoPool();
    testUnregisterWithoutPool();
    testTwice();
    testDetach();
    pthread_mutex_lock(&counters);
    a = allocs;
    f = frees;
    pthread_mutex_unlock(&counters);
    CHECK(a == f);                     /* nothing of pool left behind */
    CHECK(scanFreed(1) == 0);          /* and nothing written after its freeing */
    if (failures) { printf("hrundown: %d failure(s)\n", failures); return 1; }
    printf("Driver host rundown: %d checks of callback registration, notification, unregistration from\n"
           "inside and outside, %d notifications at once, a notification without pool, an unregistration\n"
           "while pool fails, unregistrations twice and of a freed handle refused safely (the old order caught),\n"
           "and the detach barrier in fixed interleavings with two broken barriers caught, passed.\n",
           checks, MANY);
    return 0;
}
