/* Host test of the driver host's pieces that touch nothing of the system
 * (src/host/hpure.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/hpure.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int number(const char *text, unsigned long *value)
{
    unsigned short wide[64];
    unsigned long n = 0;
    while (text[n]) { wide[n] = (unsigned char)text[n]; ++n; }
    return WhInterfaceNumber(wide, n, value);
}

/* Threads of the host's own, as a system would run them: each a flag that
 * is set while it runs, and what was done, in order. */
typedef struct { int Running, Referenced, HandleOpen; } FAKE;
static FAKE threads[2];
static char done[128];
static int refuse;
static void note(const char *s) { strcat(done, s); }
static long reference(void *context, void *handle, void **object)
{
    FAKE *t = handle;
    (void)context;
    note("r");
    if (refuse) return -1;
    ++t->Referenced;
    *object = t;
    return 0;
}
static void tell(void *context) { (void)context; note("t"); }
/* A wait returns when the thread has ended, which needs it told first. */
static void waitObject(void *context, void *object)
{
    FAKE *t = object;
    (void)context;
    CHECK(done[strlen(done) - 1] == 't' && t->Referenced);
    note("o");
    t->Running = 0;
    --t->Referenced;
}
static void waitHandle(void *context, void *handle)
{
    FAKE *t = handle;
    (void)context;
    CHECK(done[strlen(done) - 1] == 't' && t->HandleOpen);
    note("h");
    t->Running = 0;
}
static void closeHandle(void *context, void *handle) { FAKE *t = handle; (void)context; note("c"); t->HandleOpen = 0; }
static const WH_OWN_THREAD_OPS ops = { NULL, reference, tell, waitObject, waitHandle, closeHandle };
static FAKE *start(int n) { threads[n].Running = threads[n].HandleOpen = 1; threads[n].Referenced = 0; return &threads[n]; }

static void ownThreads(void)
{
    WH_OWN_THREAD a, b;
    /* The reference refused: the handle is kept, and the end waited for by
     * it before it is closed; then a later step fails with a thread that was
     * referenced. Neither runs when the host would go. */
    refuse = 1;
    done[0] = 0;
    CHECK(WhOwnThreadTake(&ops, &a, start(0)) < 0 && a.Handle == &threads[0] && !a.Object && threads[0].HandleOpen);
    WhOwnThreadEnd(&ops, &a);
    CHECK(!strcmp(done, "rthc") && !threads[0].Running && !threads[0].HandleOpen);
    refuse = 0;
    done[0] = 0;
    CHECK(WhOwnThreadTake(&ops, &b, start(1)) == 0 && b.Object == &threads[1] && !b.Handle && !threads[1].HandleOpen);
    WhOwnThreadEnd(&ops, &b);
    CHECK(!strcmp(done, "rcto") && !threads[1].Running && !threads[1].Referenced);
    /* Ended twice: nothing more. */
    WhOwnThreadEnd(&ops, &a);
    WhOwnThreadEnd(&ops, &b);
    CHECK(!strcmp(done, "rcto"));
}

int main(void)
{
    unsigned long v = 77;
    CHECK(number("\\DosDevices\\WDMIF0", &v) && v == 0);
    CHECK(number("\\dosdevices\\wdmif123456789", &v) && v == 123456789);
    v = 77;
    /* What a link is not: each was taken for interface 0 or a wrong number. */
    CHECK(!number("\\DosDevices\\WDMIF", &v) && !number("\\DosDevices\\OTHER00", &v) && !number("\\DosDevices\\WDMIF1x", &v));
    CHECK(!number("\\DosDevices\\WDMIF1\\ref", &v) && !number("\\DosDevices\\WDMIF1234567890", &v) && !number("\\DosDevices\\WDM", &v));
    CHECK(!WhInterfaceNumber(NULL, 20, &v) && v == 77);
    ownThreads();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the driver host's pure pieces: interface links, the host's own threads ended before it goes.\n", checks);
    return 0;
}
