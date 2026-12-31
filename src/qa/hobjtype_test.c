/* Host test of the object types' checks (host/hobjtypepure.h; design record
 * 0185, section 2.4), over a model of each kernel of its table: objects with
 * the header form of that release, a service table in a .data among pageable
 * sections, and counts of everything taken. Built for 32 bits, the form of
 * the objects.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hobjtypepure.h"

static const char *currentCase = "";
static int checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("line %d: %s: %s\n", __LINE__, currentCase, #c); fflush(stdout); exit(1); } } while (0)

static char base[1], closeRoutine[1], writeRoutine[1];
static int eventType[8], semaphoreType[8], fileType[8], strange[8];
typedef struct { int memory[16]; int indirect[8]; int refs, open, semaphore, count, maximum; } OBJECT;
static OBJECT objects[2];
static const WH_TYPE_ROW *row;
static int calls, stubs, stubsMade, closes, cellsRead;
static unsigned long stubIndex;
static int sayings;
static char said[256];

/* What a case bends. */
static struct {
    unsigned long Close, Write, Section, Link;      /* the stubs' indices */
    int CloseUnreadable, SemaphoreUnreadable, WrongRoutine, WrongClose, NoExport;
    int Accepts, NoObject, NoStub, BadState, BadRaise, EventFails, NoReference, Unchecked, Same, NullType, OtherKernelEvent, WrongHeader;
} bend;

static char *bodyOf(OBJECT *o) { return (char *)(o->memory + 8); }
static OBJECT *objectOf(const void *body) { return bodyOf(&objects[0]) == body ? &objects[0] : &objects[1]; }
static void setType(OBJECT *o, void *type)
{
    char *body = bodyOf(o);
    if (bend.NullType) type = 0;
    if (row->Form == WH_TYPE_AT_10) *(void **)(body - 0x10) = type;
    else {
        *(void **)(body - (row->Form == WH_TYPE_BEHIND_8 ? 8 : 0x0C)) = o->indirect;
        *(void **)((char *)o->indirect + 0x0C) = type;
    }
}
static void *trueType(OBJECT *o)
{
    return o->semaphore ? (void *)semaphoreType : (void *)eventType;
}

static unsigned long indexOf(const char *stub, unsigned char arguments)
{
    if (!strcmp(stub, "ZwClose")) return arguments == 4 ? bend.Close : WH_TYPE_NO_SERVICE;
    if (!strcmp(stub, "ZwWriteFile")) return arguments == 0x24 ? bend.Write : WH_TYPE_NO_SERVICE;
    if (!strcmp(stub, "ZwCreateSection")) return arguments == 0x1C ? bend.Section : WH_TYPE_NO_SERVICE;
    if (!strcmp(stub, "ZwCreateSymbolicLinkObject")) return arguments == 0x10 ? bend.Link : WH_TYPE_NO_SERVICE;
    CHECK(0);
    return 0;
}
static char *exportOf(const char *name)
{
    if (bend.NoExport) return 0;
    if (!strcmp(name, "NtClose")) return closeRoutine;
    CHECK(!strcmp(name, "NtWriteFile"));
    return writeRoutine;
}
/* Only the three cells the row's evidence rests on may be touched: PAGE and
 * PAGEKD, before and after .data, have no page present. */
static int cellOf(unsigned long rva, char **value)
{
    ++cellsRead;
    if (rva == row->Table + 4 * bend.Close) {
        *value = bend.WrongClose ? writeRoutine : closeRoutine;
        return !bend.CloseUnreadable;
    }
    if (rva == row->Table + 4 * bend.Write) { *value = writeRoutine; return 1; }
    CHECK(rva == row->Table + 4 * row->Semaphore);
    *value = base + row->Routine + (bend.WrongRoutine ? 4 : 0);
    return !bend.SemaphoreUnreadable;
}
static OBJECT *makeObject(int semaphore)
{
    OBJECT *o = &objects[semaphore];
    CHECK(!o->open);
    memset(o, 0, sizeof(*o));
    o->open = 1;
    o->semaphore = semaphore;
    setType(o, bend.Same || bend.WrongHeader ? (void *)strange : trueType(o));
    return o;
}
static long createEvent(void **handle)
{
    ++calls;
    if (bend.EventFails) return -1;
    *handle = makeObject(0);
    return 0;
}
static int stubMake(unsigned long index) { ++calls; if (bend.NoStub) return 0; ++stubs; ++stubsMade; stubIndex = index; return 1; }
static long stubCall(void **handle, long count, long maximum)
{
    CHECK(stubs == 1 && stubIndex == row->Semaphore);
    ++calls;
    if (count > maximum && !bend.Accepts) return WH_TYPE_BAD_PARAMETER;
    if (bend.NoObject) return -1;
    *handle = makeObject(1);
    objects[1].count = (int)count;
    objects[1].maximum = (int)maximum;
    return 0;
}
static void stubFree(void) { CHECK(stubs == 1); --stubs; }
static long reference(void *handle, void *type, void **body)
{
    OBJECT *o = handle;
    CHECK(o->open);
    if (bend.NoReference) return -1;
    if (type && type != (bend.Same ? (void *)strange : trueType(o)) && !bend.Unchecked) return WH_TYPE_MISMATCH;
    ++o->refs;
    *body = bodyOf(o);
    return 0;
}
static void release(void *body) { CHECK(objectOf(body)->refs > 0); --objectOf(body)->refs; }
static void closeHandle(void *handle) { OBJECT *o = handle; CHECK(o->open && !o->refs); o->open = 0; ++closes; }
static long state(void *body) { return objectOf(body)->count + bend.BadState; }
static long raise1(void *body) { OBJECT *o = objectOf(body); CHECK(o->semaphore && o->count < o->maximum); return bend.BadRaise ? 7 : o->count++; }
static void say(const char *what) { ++sayings; strncat(said, what, sizeof(said) - strlen(said) - 2); strcat(said, ";"); }

static void *gotEvent, *gotSemaphore, *gotKey;
static void straight(void)
{
    memset(&bend, 0, sizeof(bend));
    bend.Close = 0x0E;
    bend.Write = 0xC0;
    bend.Section = row->Section;
    bend.Link = row->Section + 2;
}
static void find(const char *name, int identified, int ownEvent)
{
    WH_TYPE_OPS ops;
    currentCase = name;
    calls = stubs = stubsMade = closes = cellsRead = sayings = 0;
    said[0] = 0;
    memset(objects, 0, sizeof(objects));
    ops.Index = indexOf;
    ops.Export = exportOf;
    ops.Base = base;
    ops.Cell = cellOf;
    ops.CreateEvent = createEvent;
    ops.StubMake = stubMake;
    ops.StubCall = stubCall;
    ops.StubFree = stubFree;
    ops.Reference = reference;
    ops.Release = release;
    ops.Close = closeHandle;
    ops.State = state;
    ops.Raise = raise1;
    ops.FileType = fileType;
    ops.EventType = ownEvent ? bend.OtherKernelEvent ? (void *)strange : (void *)eventType : 0;
    ops.Say = say;
    WhTypesFind(&ops, identified ? row : 0, &gotEvent, &gotSemaphore);
    /* Whatever happened, everything taken is given back. */
    CHECK(!stubs && !objects[0].open && !objects[1].open && !objects[0].refs && !objects[1].refs);
    /* The key's type (record 0218): the second object stands for the key. */
    calls = 0;
    gotKey = WhKeyTypeFind(&ops, identified ? row : 0, makeObject(1));
    CHECK(!objects[0].open && !objects[0].refs && objects[1].open && !objects[1].refs);
    objects[1].open = 0;
}
#define EVENT (gotEvent == eventType)
#define SEMAPHORE (gotSemaphore == semaphoreType)
#define ALONE (EVENT && !gotSemaphore)
#define BENT(name, field, value) (straight(), bend.field = (value), find(name, 1, 0))

int main(void)
{
    /* The identity; the table, CreateSection's index, NtCreateSemaphore, the
     * form, as read in each image. */
    static const unsigned long rows[5][7] = {
        { 0x2C51C0E8, 0x000C967A, 0x000C2000, 0xB1850, 0x1C, 0x70980, WH_TYPE_BEHIND_8 },
        { 0x2C921D20, 0x000C519C, 0x000C2000, 0xB1850, 0x1C, 0x70990, WH_TYPE_BEHIND_8 },
        { 0x2E6A07F7, 0x000BCFCE, 0x000BE000, 0x9DCE8, 0x1E, 0x6056E, WH_TYPE_BEHIND_C },
        { 0x2FC653BC, 0x000CEC3E, 0x000BBB80, 0x40898, 0x20, 0x4C1D6, WH_TYPE_AT_10 },
        { 0x3255A915, 0x000D90D0, 0x000D3FC0, 0x47AB8, 0x21, 0x581E6, WH_TYPE_AT_10 } };
    unsigned i;
    /* The two builds of NT 3.1 have one image size; the multiprocessor images and the service packs were
     * not read: one part of an identity is not enough. */
    CHECK(!WhTypeRow(0x2C921D20, 0x000C967A, 0x000C2000) && !WhTypeRow(0x2C51C0E8, 0x000C519C, 0x000C2000) &&
          !WhTypeRow(0x3255A937, 0x000E76AB, 0x000D3FC0));
    for (i = 0; i < 5; ++i) {
        const unsigned long *id = rows[i];
        row = WhTypeRow(id[0], id[1], id[2]);
        currentCase = "the row";
        CHECK(row != 0 && row->Semaphore == row->Section + 1);
        CHECK(row->Table == id[3] && row->Section == id[4] && row->Routine == id[5] && row->Form == (int)id[6]);
        CHECK(!WhTypeRow(id[0], id[1], id[2] + 0x1000) && !WhTypeRow(id[0], id[1] + 1, id[2]) && !WhTypeRow(id[0] + 1, id[1], id[2]));
        straight();
        find("unidentified", 0, 0);
        CHECK(!gotEvent && !gotSemaphore && !calls && !cellsRead && sayings == 1 && !gotKey);

        straight();
        find("both", 1, i >= 3);
        CHECK(EVENT && SEMAPHORE && stubsMade == 1 && closes == 3 && cellsRead == 3 && !sayings);
        CHECK(gotKey == semaphoreType && calls == 1);

        /* Table and stubs: neither the stub nor a semaphore's header is
         * reached, and the event goes on. */
        BENT("close cell unreadable", CloseUnreadable, 1); CHECK(ALONE && !stubsMade);
        BENT("semaphore cell unreadable", SemaphoreUnreadable, 1); CHECK(ALONE && !stubsMade);
        BENT("another routine", WrongRoutine, 1); CHECK(ALONE && !stubsMade);
        BENT("another close", WrongClose, 1); CHECK(ALONE && !stubsMade);
        BENT("no Nt export", NoExport, 1); CHECK(ALONE && !stubsMade && !cellsRead);
        BENT("close stub of another form", Close, WH_TYPE_NO_SERVICE); CHECK(ALONE && !stubsMade && !cellsRead);
        BENT("section stub of another form", Section, WH_TYPE_NO_SERVICE); CHECK(ALONE && !stubsMade && !cellsRead);
        BENT("section elsewhere", Section, row->Section + 1); CHECK(ALONE && !stubsMade);
        BENT("neighbours not two apart", Link, row->Section + 3); CHECK(ALONE && !stubsMade);

        /* The calls. */
        BENT("no stub", NoStub, 1); CHECK(ALONE);
        BENT("bad counts accepted", Accepts, 1); CHECK(ALONE && closes == 3);
        BENT("no semaphore made", NoObject, 1); CHECK(ALONE);
        BENT("state", BadState, 1); CHECK(ALONE);
        BENT("release", BadRaise, 1); CHECK(ALONE);
        BENT("no event made", EventFails, 1); CHECK(!gotEvent && SEMAPHORE && !gotKey);
        BENT("no reference", NoReference, 1); CHECK(!gotEvent && !gotSemaphore && !gotKey);
        BENT("a kernel that does not check", Unchecked, 1); CHECK(!gotEvent && !gotSemaphore && !gotKey);
        BENT("one type for both", Same, 1); CHECK(!gotEvent && !gotSemaphore && !gotKey);
        BENT("a header with no type", NullType, 1); CHECK(!gotEvent && !gotSemaphore && !gotKey);
        straight();
        bend.WrongHeader = bend.NoStub = 1;
        find("another word where the type should be", 1, 0); CHECK(!gotEvent && !gotSemaphore && !gotKey);
        straight();
        bend.OtherKernelEvent = 1;
        find("not the kernel's own event type", 1, 1); CHECK(!gotEvent && SEMAPHORE);
    }
    printf("hobjtype_test: %d checks of the object types over five kernels passed\n", checks);
    return 0;
}
