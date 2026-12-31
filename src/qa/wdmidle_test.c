/* Host test of idle detection (src/kernel/wdmpower.c; design record 0185,
 * section 1): the routines as both backends build them, over hooks of its
 * own that know when the lock is held and which device is gone. Memory let
 * go is overwritten and kept, so a use of it shows.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "wdmpower.c"

static int checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("line %d: %s\n", __LINE__, #c); fflush(stdout); _exit(1); } } while (0)

VOID NTAPI KeBugCheckEx(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d)
{ (void)code; (void)a; (void)b; (void)c; (void)d; abort(); }

typedef struct {
    DEVICE_OBJECT Object;
    int Refused, Gone, Requests;
    DEVICE_POWER_STATE Recorded, Asked;
} TEST_DEVICE;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static __thread int holding;
static int failAllocation, outstanding, wakes, wokeCounting;
static NTSTATUS answer;
static void (*beforeLock)(void), (*afterUnlock)(void), (*inRequest)(void);
static void (*inWait)(ULONG milliseconds);
static ULONG now;
static int wakeSet;

static void run(void (**hook)(void))
{
    void (*call)(void) = *hook;
    if (!call) return;
    *hook = NULL;
    call();
}
KIRQL WkSvcLock(VOID)
{
    CHECK(!holding);
    run(&beforeLock);
    pthread_mutex_lock(&lock);
    holding = 1;
    return 0;
}
VOID WkSvcUnlock(KIRQL old)
{
    (void)old;
    holding = 0;
    pthread_mutex_unlock(&lock);
    run(&afterUnlock);
}
PVOID WkSvcAllocate(ULONG bytes)
{
    void *p;
    CHECK(!holding);
    if (failAllocation) return NULL;
    p = malloc(bytes);
    memset(p, 0xa5, bytes);
    ++outstanding;
    return p;
}
VOID WkSvcFree(PVOID p)
{
    CHECK(!holding);
    memset(p, 0xdd, sizeof(WK_IDLE));
    --outstanding;
}
static ULONG afterStore;               /* what the increment gave before that store */
static int storeFirst;                 /* the driver stores as the increment is made */
static int busyFirst;                  /* a busy period begins then */
static int storeAfter;                 /* the driver stores just after the increment */
ULONG WkSvcIncrement(volatile ULONG *cell)
{
    CHECK(holding);
    if (storeFirst) { storeFirst = 0; *cell = 0; }
    if (busyFirst) { busyFirst = 0; ((LONG *)cell)[WK_IDLE_BUSY] = 1; }
    if (storeAfter) { storeAfter = 0; ++*cell; *cell = 0; return afterStore; }
    return ++*cell;
}
BOOLEAN WkSvcDeviceRefused(PDEVICE_OBJECT device)
{
    return (BOOLEAN)((TEST_DEVICE *)device)->Refused;
}
DEVICE_POWER_STATE WkSvcDevicePowerState(PDEVICE_OBJECT device)
{
    CHECK(holding);
    CHECK(!((TEST_DEVICE *)device)->Gone);
    return ((TEST_DEVICE *)device)->Recorded;
}
NTSTATUS WkSvcRequestPower(PDEVICE_OBJECT device, DEVICE_POWER_STATE state)
{
    TEST_DEVICE *d = (TEST_DEVICE *)device;
    CHECK(!d->Gone);
    run(&inRequest);
    CHECK(holding);
    ++d->Requests;
    d->Asked = state;
    return answer;
}
VOID WkSvcIdleWake(VOID)
{
    CHECK(!holding);
    ++wakes;
    wakeSet = 1;
    /* The thread may run to its next look at the list at once. */
    if (!idleStop) wokeCounting = idleCounting();
}
VOID WkSvcIdleWait(ULONG milliseconds)
{
    CHECK(!holding);
    if (wakeSet) { wakeSet = 0; return; }
    CHECK(inWait != NULL);
    inWait(milliseconds);
}
ULONG WkSvcIdleClock(VOID) { return now; }

static TEST_DEVICE a, b;
static PDEVICE_OBJECT A = &a.Object, B = &b.Object;
static const ULONG policy = 0xffffffffUL;

static void fresh(TEST_DEVICE *d)
{
    memset(d, 0, sizeof(*d));
    d->Object.DeviceType = 0x22;
    d->Recorded = PowerDeviceD0;
    answer = STATUS_PENDING;
}
/* IoDeleteDevice as both backends have it: on record, forgotten, gone. */
static void deleteA(void)
{
    a.Refused = 1;
    WkPoIdleForget(A);
    a.Gone = 1;
}
static void ticks(int n) { while (n--) WkPoIdleTick(); }
static PULONG begin(TEST_DEVICE *d, ULONG seconds)
{
    PULONG cell = WkPoRegisterDeviceForIdleDetection(&d->Object, 0, seconds, PowerDeviceD3);
    CHECK(cell && !*cell);
    ticks(1);                          /* the registration's own tick counts nothing */
    CHECK(!*cell && !d->Requests);
    return cell;
}
static void end(TEST_DEVICE *d) { WkPoIdleForget(&d->Object); CHECK(!idleDevices && !outstanding); fresh(d); }

static void registering(void)
{
    PULONG cell;
    fresh(&a); fresh(&b);
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3) && !outstanding);     /* no thread */
    WkPoIdleOpen();
    CHECK(!WkPoRegisterDeviceForIdleDetection(NULL, 1, 1, PowerDeviceD3));
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceUnspecified));
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceMaximum));
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 0, 0, PowerDeviceD3) && !outstanding);
    failAllocation = 1;
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3));
    failAllocation = 0;
    a.Refused = 1;
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3) && !outstanding);
    a.Refused = 0;
    /* -1 is for the two storage types, and never expires. */
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, policy, 1, PowerDeviceD3));
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, policy, PowerDeviceD3) && !outstanding);
    a.Object.DeviceType = FILE_DEVICE_DISK;
    b.Object.DeviceType = FILE_DEVICE_MASS_STORAGE;
    CHECK(WkPoRegisterDeviceForIdleDetection(A, policy, policy, PowerDeviceD3));
    CHECK(WkPoRegisterDeviceForIdleDetection(B, 5, 0, PowerDeviceD3));      /* conservation alone */
    CHECK(outstanding == 2 && !idleCounting());
    ticks(20);
    CHECK(!a.Requests && !b.Requests);
    /* The performance time-out counts, the conservation one does not. */
    cell = WkPoRegisterDeviceForIdleDetection(A, 1, 3, PowerDeviceD2);
    failAllocation = 1;                /* an entry is there: none is needed */
    CHECK(cell && WkPoRegisterDeviceForIdleDetection(A, 1, 3, PowerDeviceD2) == cell);
    failAllocation = 0;
    ticks(3);
    CHECK(!a.Requests);
    ticks(1);
    CHECK(a.Requests == 1 && a.Asked == PowerDeviceD2 && !b.Requests);
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 0, 0, PowerDeviceD3));
    *cell = 0;                         /* the cell stays the device's */
    ticks(20);
    CHECK(a.Requests == 1 && outstanding == 2);
    CHECK(WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3) == cell);
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 0, 0, PowerDeviceD3));
    WkPoIdleForget(B);
    WkPoIdleForget(A);
    CHECK(!idleDevices && !outstanding);
}

static void counting(void)
{
    PULONG cell;
    int i;
    fresh(&a);
    cell = begin(&a, 3);
    for (i = 0; i < 30; ++i) { *cell = 0; ticks(1); }       /* busy each second */
    CHECK(!a.Requests);
    *cell = 0;
    ticks(1); CHECK(!a.Requests);
    ticks(1); CHECK(!a.Requests);
    ticks(1); CHECK(a.Requests == 1 && a.Asked == PowerDeviceD3 && *cell == 3);
    ticks(10);
    CHECK(a.Requests == 1 && *cell == 3);                   /* once a spell */
    *cell = 0;
    ticks(1); CHECK(!*cell);                                /* seen; counting goes on from it */
    ticks(2); CHECK(a.Requests == 1);
    ticks(1); CHECK(a.Requests == 2);
    end(&a);

    /* One second, and a store just before and just after the increment. */
    cell = begin(&a, 1);
    *cell = 0;
    ticks(1); CHECK(a.Requests == 1 && *cell == 1);
    *cell = 0;
    ticks(1); CHECK(a.Requests == 1);
    ticks(1); CHECK(a.Requests == 2);
    end(&a);

    /* A busy store as large a time after the last tick as it can be. */
    cell = begin(&a, 2);
    ticks(1);
    *cell = 0;
    ticks(1); CHECK(!a.Requests && *cell == 1);
    ticks(1); CHECK(a.Requests == 1);
    end(&a);

    /* A store between any look at the cell and its increment. */
    cell = begin(&a, 2);
    ticks(1);
    storeFirst = 1;
    ticks(1); CHECK(!a.Requests && *cell == 1);
    ticks(1); CHECK(a.Requests == 1 && *cell == 2);
    end(&a);

    /* A busy period (record 0218): nothing is counted in it, a store of 0 or
     * none, and the whole time-out runs after it. A second one inside it, and
     * a registration made during it, do not end it. */
    cell = begin(&a, 2);
    CHECK(!((LONG *)cell)[WK_IDLE_BUSY]);
    ticks(1);
    ((LONG *)cell)[WK_IDLE_BUSY] = 2;
    ticks(5); CHECK(!a.Requests && *cell == 1);
    ((LONG *)cell)[WK_IDLE_BUSY] = 1;
    CHECK(WkPoRegisterDeviceForIdleDetection(A, 0, 2, PowerDeviceD3) == cell);
    ticks(5); CHECK(!a.Requests && !*cell && ((LONG *)cell)[WK_IDLE_BUSY] == 1);
    *cell = 0;
    ((LONG *)cell)[WK_IDLE_BUSY] = 0;
    ticks(2); CHECK(!a.Requests && *cell == 1);             /* the first is the registration's */
    ticks(1); CHECK(a.Requests == 1);
    end(&a);
    /* One that begins while the last second is counted: no request in it. */
    cell = begin(&a, 1);
    busyFirst = 1;
    ticks(5); CHECK(!a.Requests && ((LONG *)cell)[WK_IDLE_BUSY] == 1);
    *cell = 0;
    ((LONG *)cell)[WK_IDLE_BUSY] = 0;
    ticks(2); CHECK(a.Requests == 1);
    end(&a);
    /* One that begins and ends between that count and the request. */
    cell = begin(&a, 1);
    storeAfter = 1;
    afterStore = 1;
    ticks(1); CHECK(!a.Requests && !*cell && idleOf(A)->Seen == 1);
    ticks(1); CHECK(!a.Requests);
    ticks(1); CHECK(a.Requests == 1);
    end(&a);
    cell = begin(&a, 2);
    ticks(2); CHECK(a.Requests == 1);
    /* One that begins after the request: another request comes after its end. */
    ((LONG *)cell)[WK_IDLE_BUSY] = 1;
    ticks(5); CHECK(a.Requests == 1 && *cell == 2);
    *cell = 0;
    ((LONG *)cell)[WK_IDLE_BUSY] = 0;
    ticks(5); CHECK(a.Requests == 2);
    end(&a);

    /* An unknown power state: asked once a spell all the same. */
    a.Recorded = PowerDeviceUnspecified;
    cell = begin(&a, 2);
    ticks(20); CHECK(a.Requests == 1 && *cell == 2);
    end(&a);
}

/* The counter stands at the time-out on every path that sends nothing. */
static void standing(ULONG timeout)
{
    PULONG cell;
    int path;
    for (path = 0; path < 3; ++path) {
        WK_IDLE *entry;
        int requests;
        fresh(&a);
        if (path == 0) a.Recorded = PowerDeviceD3;          /* already as deep */
        if (path == 1) answer = STATUS_DELETE_PENDING;      /* refused each time */
        cell = begin(&a, timeout);
        entry = idleOf(A);
        *cell = entry->Seen = timeout - 1;
        ticks(1);
        CHECK(*cell == timeout);
        ticks(10);
        CHECK(*cell == timeout && entry->Seen == timeout);
        CHECK(a.Requests == (path == 0 ? 0 : path == 1 ? 11 : 1));
        requests = a.Requests;
        *cell = 0;
        ticks(1);
        CHECK(!*cell && !entry->Seen && a.Requests == requests);
        if (path == 0) {
            entry->Seen = *cell = timeout;
            a.Recorded = PowerDeviceD1;                     /* shallower again, without a store */
            ticks(2);
            CHECK(a.Requests == 1);
        }
        end(&a);
    }
}

/* Another thread's call, ready while the request is being made. */
static void (*meanwhile)(void);
static pthread_t other;
static volatile int entered, returned;
static void *otherThread(void *unused)
{
    (void)unused;
    __sync_synchronize();
    entered = 1;
    meanwhile();
    returned = 1;
    return NULL;
}
static void startOther(void)
{
    entered = returned = 0;
    CHECK(!pthread_create(&other, NULL, otherThread, NULL));
    while (!entered) usleep(100);
    usleep(20000);
    CHECK(!returned);                  /* it waits for the request to be made */
}
static void cancelA(void) { CHECK(!WkPoRegisterDeviceForIdleDetection(A, 0, 0, PowerDeviceD3)); }
static void againA(void) { CHECK(WkPoRegisterDeviceForIdleDetection(A, 0, 50, PowerDeviceD3)); }

static void oneLock(void)
{
    static void (*const calls[])(void) = { cancelA, againA, deleteA };
    unsigned i;
    for (i = 0; i < 3; ++i) {
        fresh(&a);
        (void)begin(&a, 1);
        meanwhile = calls[i];
        inRequest = startOther;
        ticks(1);
        CHECK(!pthread_join(other, NULL));
        CHECK(a.Requests == 1);
        ticks(10);
        CHECK(a.Requests == 1);
        if (i == 2) { CHECK(!idleDevices && !outstanding); a.Gone = a.Refused = 0; }
        else end(&a);
    }
}

static void deletions(void)
{
    /* The deletion asked for just before the registration has the lock. */
    fresh(&a);
    beforeLock = deleteA;
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3));
    CHECK(!idleDevices && !outstanding);
    ticks(5);
    /* And just after it has let it go. */
    fresh(&a);
    afterUnlock = deleteA;
    (void)WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3);
    CHECK(!idleDevices && !outstanding);
    ticks(5);
    /* A second deletion, a cancel and a registration after it. */
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 0, 0, PowerDeviceD3));
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3));
    WkPoIdleForget(A);
    /* One of two devices: the other's entry stays. */
    fresh(&a); fresh(&b);
    (void)begin(&b, 2);
    (void)begin(&a, 2);
    deleteA();
    ticks(5);
    CHECK(b.Requests == 1 && outstanding == 1);
    end(&b);
}

/* The thread, over a clock that moves as it waits. */
static int step;
static ULONG waited[16];
static void clockWait(ULONG milliseconds)
{
    CHECK(step < 16);
    waited[step] = milliseconds;
    switch (step++) {
    case 0:                                                 /* nothing to count: a registration ends the wait */
        CHECK(milliseconds == WK_IDLE_FOREVER);
        now += 7777;
        CHECK(WkPoRegisterDeviceForIdleDetection(A, 0, 2, PowerDeviceD3));
        CHECK(wokeCounting);
        break;
    case 1:                                                 /* 300 ms into the second, B again: no tick, same deadline */
        CHECK(milliseconds == 1000);
        now += 300;
        CHECK(WkPoRegisterDeviceForIdleDetection(B, 0, 60, PowerDeviceD3));
        break;
    case 2:
        CHECK(milliseconds == 700 && idleOf(A)->Fresh);
        now += 300;
        CHECK(WkPoRegisterDeviceForIdleDetection(B, 0, 60, PowerDeviceD3));
        break;
    case 3:
        CHECK(milliseconds == 400 && idleOf(A)->Fresh);
        now += 400;
        break;
    case 4:                                                 /* the first tick is done; the next comes 5 s late */
        CHECK(milliseconds == 1000 && !idleOf(A)->Fresh && !idleOf(A)->Seen);
        now += 6000;
        break;
    case 5:
        CHECK(milliseconds == 1000 && idleOf(A)->Seen == 1 && !a.Requests);
        now += 1000;
        break;
    case 6:
        CHECK(milliseconds == 1000 && a.Requests == 1);
        CHECK(!WkPoRegisterDeviceForIdleDetection(A, 0, 0, PowerDeviceD3));
        CHECK(!WkPoRegisterDeviceForIdleDetection(B, 0, 0, PowerDeviceD3));
        now += 1000;
        break;
    case 7:                                                 /* none left; one comes between the look and the wait */
        CHECK(milliseconds == WK_IDLE_FOREVER);
        now += 1000000;
        afterUnlock = againA;
        break;
    case 8:
        CHECK(milliseconds == 1000 && idleOf(A)->Enabled);
        now += 1000;
        inRequest = NULL;
        WkPoIdleClose();
        break;
    default:
        CHECK(0);
    }
}
static void threadClock(void)
{
    fresh(&a); fresh(&b);
    now = 0xfffffe00UL;                                     /* the clock wraps in the first second */
    wakeSet = 0;
    inWait = clockWait;
    WkPoIdleOpen();
    WkPoIdleRun();
    CHECK(step == 9);
    CHECK(!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3));     /* closed */
    WkPoIdleForget(A);
    WkPoIdleForget(B);
    CHECK(!idleDevices && !outstanding);
}

int main(void)
{
    alarm(60);
    registering();
    WkPoIdleForget(A);
    counting();
    standing(1);
    standing(2);
    standing(3);
    standing(0xfffffffeUL);
    oneLock();
    deletions();
    threadClock();
    printf("wdmidle_test: %d checks of idle detection passed\n", checks);
    return 0;
}
