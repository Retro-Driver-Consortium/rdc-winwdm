/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>

static WCHAR testUpcase(WCHAR ch)
{
    if (ch == 0x00e9) return 0x00c9;
    if (ch == 0x03c3) return 0x03a3;
    return ch >= 'a' && ch <= 'z' ? (WCHAR)(ch - ('a' - 'A')) : ch;
}

#define WH_UPCASE testUpcase
#include "../host/hvolatile.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
#define CHARS(s) ((ULONG)(sizeof(s) / sizeof(WCHAR) - 1))
#define MATCH(v, s, o) WhVolatileServicesChild(v, s, CHARS(s), o)
#define CURRENT u"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\"
#define SERVICES u"\\Registry\\Machine\\System\\ControlSet001\\Services"
#define NUMBERED SERVICES u"\\"
#define CONVERTED_MATCH(real, leaf) WhConvertedNameMatches(SERVICES, CHARS(SERVICES), real, CHARS(real), leaf, CHARS(leaf))

static void names(void)
{
    static const WCHAR alias[] = CURRENT u"RdcUsbDiskClassAlias";
    static const WCHAR numbered[] = NUMBERED u"RdcUsbDiskClassAlias1";
    WCHAR longName[CHARS(CURRENT) + 201];
    ULONG i;

    CHECK(WhConvertedSystem(0x0350) == TRUE);
    CHECK(WhConvertedSystem(0x0351) == TRUE);
    CHECK(WhConvertedSystem(0x0310) == FALSE);
    CHECK(WhConvertedSystem(0x0400) == FALSE);
    CHECK(WhConvertedSystem(0x0500) == FALSE);
    CHECK(WhConvertedSystem(0) == FALSE);

    CHECK(MATCH(0x0350, alias, REG_OPTION_VOLATILE));
    CHECK(MATCH(0x0351, alias, REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, numbered, REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0351, numbered, REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0351, alias, REG_OPTION_VOLATILE | 2));   /* a link create is left as given */
    CHECK(!MATCH(0x0351, alias, REG_OPTION_VOLATILE | 4));   /* backup/restore goes to the native create untouched */
    CHECK(!MATCH(0x0351, alias, REG_OPTION_VOLATILE | 4 | 2));
    CHECK(!MATCH(0x0310, alias, REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0400, alias, REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0500, alias, REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, alias, 2));
    CHECK(!MATCH(0x0350, CURRENT u"X\\Y", REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, CURRENT, REG_OPTION_VOLATILE));
    CHECK(MATCH(0x0350, CURRENT u"X\\", REG_OPTION_VOLATILE));   /* one trailing backslash is stripped */
    CHECK(!MATCH(0x0350, CURRENT u"X\\\\", REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, CURRENT u"\\", REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, u"\\Registry\\User\\System\\CurrentControlSet\\Services\\X", REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, u"\\Registry\\Machine\\Software\\CurrentControlSet\\Services\\X", REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, u"\\Registry\\Machine\\System\\ControlSet01\\Services\\X", REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, u"\\Registry\\Machine\\System\\ControlSet0001\\Services\\X", REG_OPTION_VOLATILE));
    CHECK(!MATCH(0x0350, u"\\Registry\\Machine\\System\\ControlSet00A\\Services\\X", REG_OPTION_VOLATILE));
    CHECK(MATCH(0x0351, u"\\rEGISTRY\\mACHINE\\sYSTEM\\cURRENTcONTROLsET\\sERVICES\\aLIAS", REG_OPTION_VOLATILE));
    CHECK(MATCH(0x0351, u"\\registry\\machine\\system\\currentcontrolset\\services\\alias", REG_OPTION_VOLATILE));

    for (i = 0; i < CHARS(CURRENT); ++i) longName[i] = CURRENT[i];
    for (; i < sizeof(longName) / sizeof(longName[0]); ++i) longName[i] = 'x';
    CHECK(WhVolatileServicesChild(0x0351, longName, CHARS(CURRENT) + 95, REG_OPTION_VOLATILE));
    CHECK(WhVolatileServicesChild(0x0351, longName, CHARS(CURRENT) + 96, REG_OPTION_VOLATILE));
    CHECK(WhVolatileServicesChild(0x0351, longName, CHARS(CURRENT) + 200, REG_OPTION_VOLATILE));
    CHECK(!WhVolatileServicesChild(0x0351, longName, CHARS(CURRENT) + 201, REG_OPTION_VOLATILE));
}

static void convertedNames(void)
{
    CHECK(CONVERTED_MATCH(NUMBERED u"Alias", u"Alias"));
    CHECK(!CONVERTED_MATCH(u"\\Registry\\Machine\\System\\ControlSet002\\Services\\Alias", u"Alias"));
    CHECK(!CONVERTED_MATCH(u"\\Registry\\Machine\\System\\ControlSet001\\Other\\Services\\Alias", u"Alias"));
    CHECK(!CONVERTED_MATCH(NUMBERED u"Alias\\Other", u"Alias"));
    CHECK(!CONVERTED_MATCH(SERVICES, u"Alias"));
    CHECK(!CONVERTED_MATCH(SERVICES u"-Alias", u"Alias"));
    CHECK(CONVERTED_MATCH(u"\\registry\\machine\\system\\controlset001\\services\\aLIAS", u"Alias"));
    CHECK(CONVERTED_MATCH(NUMBERED u"\u00e9\u03a3", u"\u00c9\u03c3"));
    CHECK(!CONVERTED_MATCH(NUMBERED u"AliasExtra", u"Alias"));
    CHECK(!CONVERTED_MATCH(NUMBERED u"ExtraAlias", u"Alias"));
    CHECK(!CONVERTED_MATCH(NUMBERED u"Alia", u"Alias"));
    CHECK(!CONVERTED_MATCH(NUMBERED u"Alien", u"Alias"));
}

static void leaves(void)
{
    PCWSTR leaf = NULL;
    ULONG chars = 0;
    static const WCHAR plain[] = CURRENT u"Alias";
    static const WCHAR slash[] = CURRENT u"Alias\\";

    CHECK(WhVolatileServicesLeaf(0x0351, plain, CHARS(plain), REG_OPTION_VOLATILE, &leaf, &chars));
    CHECK(leaf == plain + CHARS(CURRENT) && chars == 5);
    CHECK(WhVolatileServicesLeaf(0x0350, slash, CHARS(slash), REG_OPTION_VOLATILE, &leaf, &chars));
    CHECK(leaf == slash + CHARS(CURRENT) && chars == 5);
    CHECK(!WhVolatileServicesLeaf(0x0310, plain, CHARS(plain), REG_OPTION_VOLATILE, &leaf, &chars));
    CHECK(!WhVolatileServicesLeaf(0x0400, plain, CHARS(plain), REG_OPTION_VOLATILE, &leaf, &chars));
}

static void lists(void)
{
    WCHAR list[12] = {0, 0};
    WCHAR missingNul[] = {'O', 'n', 'e', 0};
    ULONG used = 2;

    CHECK(!WhConvertedAppend(list, 4, &used, u"One", 3));
    CHECK(used == 2 && list[0] == 0 && list[1] == 0);
    CHECK(!WhConvertedRemove(list, &used, u"One", 3));
    CHECK(WhConvertedAppend(list, 5, &used, u"One", 3));
    CHECK(used == 5 && list[3] == 0 && list[4] == 0);
    CHECK(WhConvertedAppend(list, 12, &used, u"oNE", 3));
    CHECK(used == 5 && list[0] == 'O');
    CHECK(WhConvertedAppend(list, 12, &used, u"Two", 3));
    CHECK(used == 9 && list[4] == 'T' && list[7] == 0 && list[8] == 0);
    CHECK(!WhConvertedAppend(list, 12, &used, u"Four", 4));
    CHECK(used == 9);
    CHECK(WhConvertedRemove(list, &used, u"ONE", 3));
    CHECK(used == 5 && list[0] == 'T' && list[3] == 0 && list[4] == 0);
    CHECK(WhConvertedRemove(list, &used, u"Two", 3));
    CHECK(used == 2 && list[0] == 0 && list[1] == 0);
    CHECK(!WhConvertedAppend(list, 12, &used, u"A\\B", 3));
    used = 1;
    CHECK(!WhConvertedAppend(list, 12, &used, u"One", 3));
    used = sizeof(missingNul) / sizeof(missingNul[0]);
    CHECK(!WhConvertedAppend(missingNul, used, &used, u"One", 3));
}

static void listPositions(void)
{
    WCHAR list[] = u"One\0Two\0Three\0Four\0";
    WCHAR duplicate[] = u"One\0oNE\0";
    ULONG used = sizeof(list) / sizeof(list[0]);

    CHECK(!WhConvertedRemoveAt(list, &used, 1, 2));
    CHECK(!WhConvertedRemoveAt(list, &used, 4, 2));
    CHECK(!WhConvertedRemoveAt(list, &used, used, 3));
    CHECK(used == sizeof(list) / sizeof(list[0]) && !memcmp(list, u"One\0Two\0Three\0Four\0", sizeof(list)));

    CHECK(WhConvertedRemoveAt(list, &used, 4, 3));
    CHECK(used == 16 && !memcmp(list, u"One\0Three\0Four\0", used * sizeof(WCHAR)));
    CHECK(WhConvertedRemoveAt(list, &used, 0, 3));
    CHECK(used == 12 && !memcmp(list, u"Three\0Four\0", used * sizeof(WCHAR)));
    CHECK(WhConvertedRemoveAt(list, &used, 6, 4));
    CHECK(used == 7 && !memcmp(list, u"Three\0", used * sizeof(WCHAR)));
    CHECK(WhConvertedRemoveAt(list, &used, 0, 5));
    CHECK(used == 2 && !list[0] && !list[1]);

    used = sizeof(duplicate) / sizeof(duplicate[0]);
    CHECK(WhConvertedRemoveAt(duplicate, &used, 4, 3));
    CHECK(used == 5 && !memcmp(duplicate, u"One\0", used * sizeof(WCHAR)));
}

static void unicodeLeaves(void)
{
    WCHAR list[16] = u"One\0\u00e9\u03a3\0Two\0";
    static const WCHAR leaf[] = u"\u00c9\u03c3";
    ULONG used = CHARS(u"One\0\u00e9\u03a3\0Two\0") + 1;
    ULONG start = whConvertedFind(list, leaf, CHARS(leaf));

    CHECK(start == 4);
    CHECK(WhConvertedAppend(list, 16, &used, leaf, CHARS(leaf)));
    CHECK(used == 12 && !memcmp(list, u"One\0\u00e9\u03a3\0Two\0", used * sizeof(WCHAR)));
    CHECK(WhConvertedRemoveAt(list, &used, start, CHARS(leaf)));
    CHECK(used == 9 && !memcmp(list, u"One\0Two\0", used * sizeof(WCHAR)));
}

/* Trace each operation and the handle table it used. An image in System
 * shares its table with the host, but its handle still belongs to the image. */
enum { SYSTEM_TABLE = 1, CALLER_TABLE };
enum { PROBE_HANDLE, RECORD_HANDLE, KEY_HANDLE, FORGET_HANDLE, IMAGE_HANDLE, THREAD_HANDLE, PORT_HANDLE, CHILD_HANDLE, WALK_HANDLE, NESTED_HANDLE, NESTED_PROBE_HANDLE, HANDLE_COUNT };
enum { WRONG_CONTEXT = 1, WRONG_OWNER = 2, IMAGE_CLOSE = 4, IMAGE_SOURCE = 8, HANDLE_LEAK = 16, BAD_REFERENCE = 32, WRONG_SUBJECT = 64, GATE_BUSY = 128 };

typedef struct {
    int Owner, Opened, Closed;
    char Source;
} FAKE_HANDLE;
typedef struct {
    char Op;
    int Table, Posted, Owner, Group, Level;
    FAKE_HANDLE *Handle;
} FAKE_EVENT;
typedef struct {
    const char *Trace;
    NTSTATUS Status;
    char Failure;
    int Exists, LostRace, DeleteFails, Absent, Forward, OpensImage, Posts;
} CREATE_CASE;

static struct {
    const CREATE_CASE *Case;
    int CallerTable, Table, Posted, Attempts, Posts, SystemChecks;
    int Count, References, RefErrors, StableKey, Recorded;
    int Port, Nested, Owner, Group, CallerOwner, CallerGroup, Level, CallerLevel;
    int Captured, Released, MissingName, OldSubject, RequestedOwner;
    int GateHeld, GateErrors, CheckDispatch, Callbacks, Copies;
    int Completions, OwnerAtCompletion;
    WH_CONVERT_EXCEPTION Exception;
    int ValuePresent, ExpandValue;
    PCWSTR ExpandText;
    FAKE_HANDLE Handle[HANDLE_COUNT];
    FAKE_HANDLE *Image;
    FAKE_EVENT Event[80];
} fake;

#define TEST_ERROR STATUS_UNSUCCESSFUL
#define TEST_UNSUPPORTED ((NTSTATUS)0xC00000BBL)

static void fakeEvent(char op, FAKE_HANDLE *handle)
{
    FAKE_EVENT *event = &fake.Event[fake.Count++];
    event->Op = op;
    event->Table = fake.Table;
    event->Posted = fake.Posted;
    event->Handle = handle;
    event->Owner = fake.Owner;
    event->Group = fake.Group;
    event->Level = fake.Level;
}

static FAKE_HANDLE *fakeHandle(int id, char source)
{
    FAKE_HANDLE *handle = &fake.Handle[id];
    handle->Owner = fake.Table;
    handle->Source = source;
    ++handle->Opened;
    return handle;
}

static int fakeIsSystem(void)
{
    ++fake.SystemChecks;
    return fake.Table == SYSTEM_TABLE;
}

static NTSTATUS fakeRun(void (*routine)(void *), void *argument, WH_CONVERT_EXCEPTION *exception)
{
    routine(argument);
    if (!fake.Exception.Raised) return STATUS_SUCCESS;
    *exception = fake.Exception;
    return TEST_ERROR;
}

static void fakeDone(void *argument)
{
    int *done = argument;
    ++*done;
    fake.OwnerAtCompletion = fake.Owner;
}

static NTSTATUS fakePost(void (*routine)(void *), void *argument, WH_CONVERT_EXCEPTION *exception)
{
    NTSTATUS status;
    int done = 0;

    if (fake.CheckDispatch && (!fake.GateHeld || fake.Posted)) ++fake.GateErrors;
    ++fake.Attempts;
    if (fake.Case->Absent) return STATUS_INSUFFICIENT_RESOURCES;
    ++fake.Posts;
    fake.Posted = 1;
    fake.Table = SYSTEM_TABLE;
    WhCompleteRequest(fakeRun, routine, argument, exception, &status, fakeDone, &done);
    fake.Completions += done;
    fake.Table = fake.CallerTable;
    fake.Posted = 0;
    return status;
}

static void fakeClose(HANDLE handle)
{
    FAKE_HANDLE *key = (FAKE_HANDLE *)handle;
    ++key->Closed;
    fakeEvent('X', key);
}

static NTSTATUS fakeProbe(void *context, HANDLE *handle)
{
    const CREATE_CASE *test = (const CREATE_CASE *)context;

    if (test->Exists) *handle = fakeHandle(fake.Nested ? NESTED_PROBE_HANDLE : PROBE_HANDLE, 'P');
    fakeEvent('P', (FAKE_HANDLE *)*handle);
    return test->Failure == 'P' ? TEST_ERROR : STATUS_SUCCESS;
}

static NTSTATUS fakeRecord(void *context)
{
    const CREATE_CASE *test = (const CREATE_CASE *)context;
    FAKE_HANDLE *handle = fakeHandle(RECORD_HANDLE, 'R');

    fakeEvent('R', handle);
    fakeClose(handle);
    if (test->Failure == 'R') return TEST_ERROR;
    fake.Recorded = 1;
    return STATUS_SUCCESS;
}

typedef struct {
    const CREATE_CASE *Test;
    HANDLE *Handle;
    ULONG *Disposition;
} FAKE_CREATE;

#define TEST_INVALID_OWNER ((NTSTATUS)0xc000005aL)

static NTSTATUS fakeEnterSubject(void *context)
{
    (void)context;
    if (fake.Captured > fake.Released) {
        fake.Owner = fake.CallerOwner;
        fake.Group = fake.CallerGroup;
        fake.Level = fake.CallerLevel;
    }
    return STATUS_SUCCESS;
}

static void fakeLeaveSubject(void *context)
{
    (void)context;
    if (fake.Captured > fake.Released) {
        fake.Owner = SYSTEM_TABLE;
        fake.Group = SYSTEM_TABLE;
        fake.Level = -1;
    }
}

static NTSTATUS fakeNativeCreate(void *context)
{
    FAKE_CREATE *create = context;
    const CREATE_CASE *test = create->Test;
    HANDLE *handle = create->Handle;
    ULONG *disposition = create->Disposition;

    if (fake.RequestedOwner && fake.RequestedOwner != fake.Owner) {
        fakeEvent('C', NULL);
        return TEST_INVALID_OWNER;
    }

    if (test->Failure != 'C') {
        *handle = fakeHandle(KEY_HANDLE, 'C');
        *disposition = test->LostRace ? REG_OPENED_EXISTING_KEY : REG_CREATED_NEW_KEY;
        fake.StableKey = 1;
    }
    fakeEvent('C', test->Failure == 'C' ? NULL : (FAKE_HANDLE *)*handle);
    return test->Failure == 'C' ? TEST_ERROR : STATUS_SUCCESS;
}

static NTSTATUS fakeNativeGuard(void *context)
{
    FAKE_CREATE *create = context;
    if (create->Test->Failure != 'E') return fakeNativeCreate(context);
    fakeEvent('C', NULL);
    fake.Exception.Raised = TRUE;
    fake.Exception.Code = TEST_INVALID_OWNER;
    return TEST_ERROR;
}

static NTSTATUS fakeCreate(void *context, HANDLE *handle, ULONG *disposition)
{
    FAKE_CREATE create = { context, handle, disposition };

    if (fake.OldSubject) return fakeNativeCreate(&create);
    return WhCreateWithSubject(fakeEnterSubject, fakeLeaveSubject, NULL, fakeNativeGuard, &create);
}

static NTSTATUS fakeSet(void *context, HANDLE handle)
{
    const CREATE_CASE *test = (const CREATE_CASE *)context;
    fakeEvent('M', (FAKE_HANDLE *)handle);
    return test->Failure == 'M' ? TEST_ERROR : STATUS_SUCCESS;
}

static NTSTATUS fakeReference(void *context, HANDLE handle, void **object)
{
    (void)context;
    fakeEvent('Q', (FAKE_HANDLE *)handle);
    if (fake.Case->Failure == 'Q') return TEST_ERROR;
    ++fake.References;
    *object = handle;
    return STATUS_SUCCESS;
}

static NTSTATUS fakeOpen(void *context, void *object)
{
    const CREATE_CASE *test = (const CREATE_CASE *)context;

    if (fake.References != 1 || object != &fake.Handle[KEY_HANDLE] ||
        fake.Handle[KEY_HANDLE].Closed) ++fake.RefErrors;
    if (fake.Port) fakeEvent('H', fakeHandle(PORT_HANDLE, 'H'));
    else {
        if (test->Failure != 'O') fake.Image = fakeHandle(IMAGE_HANDLE, 'O');
        fakeEvent('O', fake.Image);
    }
    return test->Failure == 'O' ? TEST_ERROR : STATUS_SUCCESS;
}

static void fakeDelete(HANDLE handle)
{
    fakeEvent('D', (FAKE_HANDLE *)handle);
    if (!fake.Case->DeleteFails) fake.StableKey = 0;
}

static void fakeForget(void *context)
{
    FAKE_HANDLE *handle = fakeHandle(FORGET_HANDLE, 'F');

    if (context != fake.Case) ++fake.RefErrors;
    fakeEvent('F', handle);
    fakeClose(handle);
    fake.Recorded = 0;
}

static void fakeDereference(void *object)
{
    fakeEvent('U', NULL);
    if (fake.References != 1 || object != &fake.Handle[KEY_HANDLE]) ++fake.RefErrors;
    --fake.References;
}

static const WH_CONVERT_OPS fakeOps = {
    fakeIsSystem, fakeRun, fakePost, fakeProbe, fakeRecord, fakeCreate, fakeSet, fakeReference,
    fakeOpen, fakeDelete, fakeClose, fakeForget, fakeDereference
};

static void initCreate(const CREATE_CASE *test, int system)
{
    memset(&fake, 0, sizeof(fake));
    fake.Case = test;
    fake.Table = fake.CallerTable = system ? SYSTEM_TABLE : CALLER_TABLE;
    fake.Owner = fake.Group = SYSTEM_TABLE;
    fake.Level = fake.CallerLevel = -1;
    fake.CallerOwner = system ? SYSTEM_TABLE : 101;
    fake.CallerGroup = system ? SYSTEM_TABLE : 102;
}

static unsigned int handleViolations(void)
{
    unsigned int violations = 0;
    int i;

    for (i = 0; i < fake.Count; ++i) {
        const FAKE_EVENT *event = &fake.Event[i];
        const FAKE_HANDLE *handle = event->Handle;
        int inCaller = event->Op == 'O' || (!fake.Port && event->Op == 'U') || event->Op == 'B';
        int creates = event->Op == 'C' || event->Op == 'N' || event->Op == 'S';
        int owner = creates ? fake.CallerOwner : SYSTEM_TABLE;
        int group = creates ? fake.CallerGroup : SYSTEM_TABLE;

        if (event->Table != (inCaller ? fake.CallerTable : SYSTEM_TABLE) ||
            (inCaller && event->Posted)) violations |= WRONG_CONTEXT;
        if (handle && handle->Owner != event->Table) violations |= WRONG_OWNER;
        if (event->Op == 'X' && handle == &fake.Handle[IMAGE_HANDLE]) violations |= IMAGE_CLOSE;
        if (fake.CheckDispatch && (event->Owner != owner || event->Group != group ||
            event->Level != (creates ? fake.CallerLevel : -1))) violations |= WRONG_SUBJECT;
    }
    for (i = 0; i < HANDLE_COUNT; ++i) {
        const FAKE_HANDLE *handle = &fake.Handle[i];

        if (!handle->Opened) continue;
        if (i == IMAGE_HANDLE) {
            if (fake.Image != handle || handle->Source != 'O' || handle->Owner != fake.CallerTable ||
                handle->Opened != 1) violations |= IMAGE_SOURCE;
        } else {
            if (handle->Owner != SYSTEM_TABLE) violations |= WRONG_OWNER;
            if (handle->Opened != 1 || handle->Closed != 1) violations |= HANDLE_LEAK;
        }
    }
    if (fake.References || fake.RefErrors || fake.Captured != fake.Released || fake.Copies) violations |= BAD_REFERENCE;
    if (fake.GateErrors || fake.GateHeld || fake.Posted) violations |= GATE_BUSY;
    return violations;
}

static const CREATE_CASE createCases[] = {
    /* Existing key, new key, lost race, then the rollback paths. */
    { "PX",             STATUS_SUCCESS, 0,   1, 0, 0, 0, 1, 0, 1 },
    { "PRXCMQOUX",      STATUS_SUCCESS, 0,   0, 0, 0, 0, 0, 1, 2 },
    { "PRXCXFX",        STATUS_SUCCESS, 0,   0, 1, 0, 0, 1, 0, 1 },
    { "PRXCMDXFX",      TEST_ERROR,     'M', 0, 0, 0, 0, 0, 0, 1 },
    { "PRXCMDXFX",      TEST_ERROR,     'M', 0, 0, 1, 0, 0, 0, 1 },
    { "PRXCMQDXFX",     TEST_ERROR,     'Q', 0, 0, 0, 0, 0, 0, 1 },
    { "PRXCMQOUDXFX",   TEST_ERROR,     'O', 0, 0, 0, 0, 0, 0, 2 },
    { "P",              TEST_ERROR,     'P', 0, 0, 0, 0, 0, 0, 1 },
    { "PRX",            TEST_ERROR,     'R', 0, 0, 0, 0, 0, 0, 1 },
    { "PRXCFX",         TEST_ERROR,     'C', 0, 0, 0, 0, 0, 0, 1 },
    { "",               STATUS_INSUFFICIENT_RESOURCES, 0, 0, 0, 0, 1, 0, 0, 0 }
};

static void checkCreate(const CREATE_CASE *test, int system, ULONG version)
{
    BOOLEAN forward = TRUE;
    int i, posts, supported = WhConvertedSystem(version);
    const char *trace = supported ? test->Trace : "";

    initCreate(test, system);
    CHECK(WhConvertedCreate(&fakeOps, version, (void *)test, FALSE, &forward, NULL) ==
        (supported ? test->Status : TEST_UNSUPPORTED));
    CHECK(forward == (supported && test->Forward));
    CHECK((fake.Image != NULL) == (supported && test->OpensImage));
    CHECK(fake.Count == (int)strlen(trace));
    for (i = 0; i < fake.Count && trace[i]; ++i) CHECK(fake.Event[i].Op == trace[i]);
    CHECK(!handleViolations());
    CHECK(fake.Recorded == (supported && test->OpensImage));
    CHECK(fake.StableKey == (supported && (test->OpensImage || test->LostRace || test->DeleteFails)));
    posts = supported && !system ? test->Posts : 0;
    CHECK(fake.Posts == posts);
    CHECK(fake.Attempts == posts + (supported && !system && test->Absent));
    if (!supported) CHECK(!fake.SystemChecks);
}

static void creating(void)
{
    unsigned int i;
    int system;

    CREATE_CASE directWithoutThread = createCases[1];

    directWithoutThread.Absent = 1;
    for (system = 0; system <= 1; ++system) {
        for (i = 0; i < sizeof(createCases) / sizeof(createCases[0]); ++i) {
            if (system && createCases[i].Absent) continue;
            checkCreate(&createCases[i], system, system ? 0x0350 : 0x0351);
        }
        checkCreate(&createCases[1], system, 0x0310);
        checkCreate(&createCases[1], system, 0x0400);
    }
    checkCreate(&directWithoutThread, 1, 0x0351);
}

static void oldFlow(void)
{
    unsigned int violations;
    HANDLE probe = NULL;

    /* An existing key made the old probe open and close in the caller. */
    initCreate(&createCases[0], 0);
    fakeProbe((void *)fake.Case, &probe);
    fakeClose(probe);
    CHECK((handleViolations() & (WRONG_CONTEXT | WRONG_OWNER)) == (WRONG_CONTEXT | WRONG_OWNER));

    /* A failed marker closed both a step thread handle and the image's
     * own handle, which the native create had made in the caller. */
    initCreate(&createCases[3], 0);
    fakeClose(fakeHandle(THREAD_HANDLE, 'T'));
    fake.Image = fakeHandle(IMAGE_HANDLE, 'C');
    fakeEvent('C', fake.Image);
    fakeClose(fake.Image);
    violations = WRONG_CONTEXT | WRONG_OWNER | IMAGE_CLOSE | IMAGE_SOURCE;
    CHECK((handleViolations() & violations) == violations);
}

static void fakeHostKeyWork(void *argument)
{
    int *opens = (int *)argument;
    CHECK(fakeIsSystem());
    ++*opens;
}

static void hostKeyRouting(void)
{
    int opens = 0;

    initCreate(&createCases[0], 0);
    CHECK(WhInSystem(&fakeOps, fakeHostKeyWork, &opens, NULL) == STATUS_SUCCESS);
    CHECK(opens == 1 && fake.Attempts == 1 && fake.Posts == 1 && !fakeIsSystem());

    initCreate(&createCases[0], 1);
    CHECK(WhInSystem(&fakeOps, fakeHostKeyWork, &opens, NULL) == STATUS_SUCCESS);
    CHECK(opens == 2 && !fake.Attempts && !fake.Posts);

    initCreate(&createCases[10], 0);
    CHECK(WhInSystem(&fakeOps, fakeHostKeyWork, &opens, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(opens == 2 && fake.Attempts == 1 && !fake.Posts && !fakeIsSystem());
}

typedef struct {
    FAKE_HANDLE *Key;
    int Id;
    char Operation;
} FAKE_KEY_CALL;

static NTSTATUS fakeKeyCreate(void *argument)
{
    FAKE_KEY_CALL *call = argument;

    if (call->Key) fakeEvent('S', call->Key);
    call->Key = fakeHandle(call->Id, call->Operation);
    fakeEvent(call->Operation, call->Key);
    return STATUS_SUCCESS;
}

static void fakeKeyWork(void *argument)
{
    FAKE_KEY_CALL *call = argument;

    switch (call->Operation) {
    case 'N': case 'S':
        WhCreateWithSubject(fakeEnterSubject, fakeLeaveSubject, NULL, fakeKeyCreate, call);
        break;
    case 'o':
        fakeEvent('p', call->Key);
        call->Key = fakeHandle(call->Id, 'o');
        fakeEvent('o', call->Key);
        break;
    case 'X':
        fakeClose(call->Key);
        break;
    default:
        fakeEvent(call->Operation, call->Key);
        break;
    }
}

static NTSTATUS fakeDispatch(void (*routine)(void *), void *argument)
{
    NTSTATUS status;

    if (fake.GateHeld || fake.Posted) {
        ++fake.GateErrors;
        return TEST_ERROR;
    }
    fake.GateHeld = 1;
    status = WhInSystem(&fakeOps, routine, argument, NULL);
    fake.GateHeld = 0;
    return status;
}

static void fakeKeyCall(FAKE_HANDLE *key, char operation)
{
    FAKE_KEY_CALL call = { key, 0, operation };

    CHECK(fakeDispatch(fakeKeyWork, &call) == STATUS_SUCCESS);
}

static NTSTATUS fakeRegistryCreate(const CREATE_CASE *test, BOOLEAN port, FAKE_HANDLE **key)
{
    NTSTATUS status;
    BOOLEAN forward;

    if (fake.GateHeld || fake.Posted) {
        ++fake.GateErrors;
        return TEST_ERROR;
    }
    if (fake.MissingName) return ((NTSTATUS)0xc000007aL); /* STATUS_PROCEDURE_NOT_FOUND */
    if (port && test->Absent) return STATUS_INSUFFICIENT_RESOURCES;
    if (fake.CallerTable != SYSTEM_TABLE) ++fake.Captured;
    fake.GateHeld = 1;
    status = WhConvertedCreate(&fakeOps, 0x0351, (void *)test, port, &forward, NULL);
    if (forward && port) {
        FAKE_KEY_CALL call = { NULL, fake.Nested ? NESTED_HANDLE : PORT_HANDLE, 'N' };
        status = WhInSystem(&fakeOps, fakeKeyWork, &call, NULL);
    }
    fake.GateHeld = 0;
    if (fake.CallerTable != SYSTEM_TABLE) ++fake.Released;
    if (port && NT_SUCCESS(status)) *key = &fake.Handle[fake.Nested ? NESTED_HANDLE : PORT_HANDLE];
    return status;
}

/* Bind the real query table walk to System-table fakes. */
static PVOID regAlloc(SIZE_T bytes)
{
    PVOID result = calloc(1, bytes);
    if (result) ++fake.Copies;
    return result;
}
static VOID regFree(PVOID p) { if (p) { --fake.Copies; free(p); } }
static VOID regCopy(PVOID to, const VOID *from, ULONG bytes) { memcpy(to, from, bytes); }
static ULONG regLength(PCWSTR s) { ULONG n = 0; while (n < 0x8000 && s[n]) ++n; return n; }
static NTSTATUS regString(PCWSTR s, PUNICODE_STRING text)
{
    text->Buffer = (PWSTR)s;
    text->MaximumLength = text->Length = regLength(s) * sizeof(WCHAR);
    return STATUS_SUCCESS;
}
#define WK_REG_NONE 0
#define WK_REG_SZ 1
#define WK_REG_EXPAND_SZ 2
#define WK_REG_MULTI_SZ 7
static BOOLEAN regIsString(ULONG type) { return type == 1 || type == 2 || type == 7; }
static ULONG WhNtVersion = 0x0351;

static NTSTATUS regOpenRelative(ULONG flags, PCWSTR path, BOOLEAN create, PHANDLE key)
{
    CHECK(flags == RTL_REGISTRY_HANDLE && !create);
    *key = (HANDLE)path;
    return STATUS_SUCCESS;
}

#define NTQ_SUBKEY_ACCESS 0x02000000UL /* MAXIMUM_ALLOWED */
static NTSTATUS regZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    FAKE_KEY_CALL call = { attributes->RootDirectory, WALK_HANDLE, 'o' };
    NTSTATUS status;

    CHECK(access == 0x02000000UL && attributes->ObjectName->Buffer[0] == 'S');
    status = fakeDispatch(fakeKeyWork, &call);
    if (NT_SUCCESS(status)) *key = call.Key;
    return status;
}

static VOID regClose(HANDLE key) { fakeKeyCall(key, 'X'); }

typedef struct {
    HANDLE Key;
    PUNICODE_STRING Name;
    ULONG Index;
    PVOID Buffer;
    ULONG Length;
    PULONG Result;
    NTSTATUS Status;
} FAKE_VALUE_CALL;

static void fakeValueRead(void *argument)
{
    static const WCHAR name[] = u"Value";
    PCWSTR literal = fake.ExpandText ? fake.ExpandText : u"%NAME%";
    const ULONG value = 73;
    ULONG bytes = fake.ExpandValue ? (regLength(literal) + 1) * sizeof(WCHAR) : sizeof(value);
    FAKE_VALUE_CALL *call = argument;
    KEY_VALUE_FULL_INFORMATION *info = call->Buffer;

    fakeEvent(call->Name ? 'v' : 'e', call->Key);
    if (!fake.ValuePresent || call->Index) {
        call->Status = call->Name ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_NO_MORE_ENTRIES;
        return;
    }
    *call->Result = offsetof(KEY_VALUE_FULL_INFORMATION, Name) + sizeof(name) + bytes;
    if (call->Length < *call->Result) {
        call->Status = STATUS_BUFFER_TOO_SMALL;
        return;
    }
    info->Type = fake.ExpandValue ? WK_REG_EXPAND_SZ : REG_DWORD;
    info->DataLength = bytes;
    info->DataOffset = *call->Result - bytes;
    info->NameLength = sizeof(name) - sizeof(WCHAR);
    memcpy(info->Name, name, sizeof(name));
    memcpy((UCHAR *)info + info->DataOffset, fake.ExpandValue ? (const void *)literal : &value, bytes);
    call->Status = STATUS_SUCCESS;
}

static NTSTATUS regZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG result)
{
    FAKE_VALUE_CALL call = { key, name, 0, buffer, length, result, TEST_ERROR };
    NTSTATUS status;

    CHECK(kind == KeyValueFullInformation && name && name->Buffer[0] == 'V');
    status = fakeDispatch(fakeValueRead, &call);
    return NT_SUCCESS(status) ? call.Status : status;
}

static NTSTATUS regZwEnumerateValueKey(HANDLE key, ULONG index, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG result)
{
    FAKE_VALUE_CALL call = { key, NULL, index, buffer, length, result, TEST_ERROR };
    NTSTATUS status;

    CHECK(kind == KeyValueFullInformation);
    status = fakeDispatch(fakeValueRead, &call);
    return NT_SUCCESS(status) ? call.Status : status;
}

static void fakeValueDelete(void *argument)
{
    fakeEvent('d', argument);
    fake.ValuePresent = 0;
}

static NTSTATUS regZwDeleteValueKey(HANDLE key, PUNICODE_STRING name)
{
    CHECK(name->Buffer[0] == 'V');
    return fakeDispatch(fakeValueDelete, key);
}
#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xc0000005L)
static NTSTATUS convertedGetEnvironment(PVOID state, const WCHAR *text, ULONG bytes, PVOID *environment);
#define NTQ_GET_ENVIRONMENT(state, text, bytes, result) \
    ((state) ? convertedGetEnvironment(state, text, bytes, result) : STATUS_SUCCESS)
#define NTQ_EXPANSION_CHARS 0x7fffUL
#define NTQ_REFERENCE(key, object) STATUS_SUCCESS
#define NTQ_DELETE_VALUE(key, name, borrowed, object) regZwDeleteValueKey(key, name)
/* This fixture only submits borrowed bases and owns its mock subkeys. */
#define ntRegOpen(relative, path, create, access, key) regOpenRelative(relative, path, create, key)
#define regRelease(object) ((void)(object))
#include "../host/hregnt.h"
#undef regRelease
#undef ntRegOpen
#undef NTQ_DELETE_VALUE
#undef NTQ_REFERENCE
#undef NTQ_GET_ENVIRONMENT
#undef NTQ_EXPANSION_CHARS

static struct {
    UCHAR Pad[0x30];
    PUCHAR Peb;
} testTeb;
static struct {
    UCHAR Pad[0x10];
    PUCHAR Parameters;
} testPeb;
static struct {
    UCHAR Pad[0x48];
    PWSTR Environment;
} testParameters;
static WCHAR testEnvironment[0x8000];
static unsigned int tebReads, environmentReads, faultRead, nativeQueries, environmentRaises;
static PUCHAR fakeTeb;
static PCWSTR expectedText;
static ULONG expectedType;
static jmp_buf environmentFault;

typedef struct {
    HANDLE Handle;
    WH_CONVERT_EXCEPTION *Exception;
} CONVERTED_WALK_KEY;

typedef struct {
    CONVERTED_WALK_KEY Base, Subkey;
    WH_CONVERT_EXCEPTION Exception;
} CONVERTED_WALK;

static PUCHAR convertedReadTeb(void)
{
    CHECK(fake.Table == CALLER_TABLE && !fake.Posted && !fake.GateHeld);
    ++tebReads;
    return fakeTeb;
}

static BOOLEAN convertedUserRange(const VOID *address, ULONG bytes)
{
    ULONG_PTR at = (ULONG_PTR)address, base = (ULONG_PTR)testEnvironment;

    if (at >= base && at - base < sizeof(testEnvironment)) {
        if (++environmentReads == faultRead) longjmp(environmentFault, 1);
        return at - base <= sizeof(testEnvironment) - bytes;
    }
    return address == &testTeb || address == &testPeb || address == &testParameters;
}

static void convertedSaveException(WH_CONVERT_EXCEPTION *exception, NTSTATUS code)
{
    exception->Raised = TRUE;
    exception->Code = code;
}

static int convertedIsSystem(void) { return fake.Table == SYSTEM_TABLE; }

static NTSTATUS RtlQueryRegistryValues(ULONG relative, PWSTR path, PRTL_QUERY_REGISTRY_TABLE table,
    PVOID context, PVOID environment)
{
    CHECK(relative == RTL_REGISTRY_HANDLE && path && table && !context && !environment);
    ++nativeQueries;
    return STATUS_SUCCESS;
}

static NTSTATUS convertedQueryWalk(ULONG relative, PCWSTR path, PRTL_QUERY_REGISTRY_TABLE table,
    PVOID context, PVOID environment, BOOLEAN remoteRoot)
{
    CONVERTED_WALK_KEY *base = (CONVERTED_WALK_KEY *)path;

    return ntqWalk(relative, (PCWSTR)base->Handle, table, context, environment, remoteRoot);
}

static void convertedCloseWalkKey(CONVERTED_WALK_KEY *entry) { regClose(entry->Handle); }

static NTSTATUS convertedRaise(NTSTATUS status, const WH_CONVERT_EXCEPTION *exception)
{
    if (exception->Raised) {
        CHECK(fake.Table == CALLER_TABLE && !fake.Posted && !fake.Copies);
        CHECK(status == exception->Code);
        ++environmentRaises;
    }
    return status;
}

/* Exercise the caller-side code with a fake PCR and a fault during a copy. */
#define WH_TEST_REG_ENVIRONMENT
#define NTQ_CAPTURE_TRY if (!setjmp(environmentFault))
#define NTQ_CAPTURE_EXCEPT else
#define __try
#define __finally
#define GetExceptionCode() STATUS_ACCESS_VIOLATION
#include "../host/hreg.c"
#undef GetExceptionCode
#undef __finally
#undef __try
#undef NTQ_CAPTURE_EXCEPT
#undef NTQ_CAPTURE_TRY
#undef WH_TEST_REG_ENVIRONMENT

static NTSTATUS NTAPI fakeQueryRoutine(PWSTR name, ULONG type, PVOID data, ULONG bytes, PVOID context, PVOID entry)
{
    FAKE_HANDLE *nested = NULL;
    FAKE_HANDLE *key = context;
    ULONG value;

    (void)entry;
    CHECK(!fake.GateHeld && !fake.Posted);
    CHECK(fake.Table == fake.CallerTable);
    memcpy(&value, data, sizeof(value));
    CHECK(name[0] == 'V' && type == REG_DWORD && bytes == sizeof(value) && value == 73);
    fakeEvent('B', NULL);
    ++fake.Callbacks;
    /* A fresh qualifying create can take the gate and post again. */
    fake.Nested = 1;
    CHECK(fakeRegistryCreate(&createCases[0], TRUE, &nested) == STATUS_SUCCESS);
    fake.Nested = 0;
    if (nested) fakeKeyCall(nested, 'X');
    CHECK(key == &fake.Handle[CHILD_HANDLE]);
    return STATUS_SUCCESS;
}

static void fakeQueryValues(FAKE_HANDLE *key, int named)
{
    RTL_QUERY_REGISTRY_TABLE table[3];
    int first = fake.Count;

    memset(table, 0, sizeof(table));
    table[0].Flags = RTL_QUERY_REGISTRY_SUBKEY;
    table[0].Name = (PWSTR)u"Sub";
    table[1].Flags = RTL_QUERY_REGISTRY_DELETE;
    table[1].QueryRoutine = fakeQueryRoutine;
    if (named) table[1].Name = (PWSTR)u"Value";
    fake.ValuePresent = 1;
    CHECK(ntqWalk(RTL_REGISTRY_HANDLE, (PCWSTR)key, table, key, NULL, FALSE) == STATUS_SUCCESS);
    CHECK(fake.Event[first].Op == 'p' && fake.Event[first].Handle == key);
    CHECK(fake.Event[first].Table == SYSTEM_TABLE && fake.Event[first].Posted == (fake.CallerTable != SYSTEM_TABLE));
    CHECK(!key->Closed);
    CHECK(fake.Callbacks == 1 && !fake.ValuePresent);
}

static NTSTATUS NTAPI queryLiteral(PWSTR name, ULONG type, PVOID data, ULONG bytes, PVOID context, PVOID entry)
{
    static const WCHAR literal[] = u"%NAME%";

    (void)context;
    (void)entry;
    CHECK(fake.Table == CALLER_TABLE && !fake.GateHeld);
    if (fake.ExpandValue) {
        CHECK(name && type == WK_REG_SZ && data && bytes == sizeof(literal));
        CHECK(data && bytes == sizeof(literal) && !memcmp(data, literal, sizeof(literal)));
    } else CHECK(!name && !type && !data && !bytes);
    ++fake.Callbacks;
    return STATUS_SUCCESS;
}

static void queryBorrowedBase(void)
{
    FAKE_HANDLE *key;
    RTL_QUERY_REGISTRY_TABLE table[2];

    initCreate(&createCases[1], 0);
    fake.CheckDispatch = 1;
    key = &fake.Handle[PORT_HANDLE];
    memset(table, 0, sizeof(table));
    table[0].QueryRoutine = queryLiteral;
    table[0].Flags = RTL_QUERY_REGISTRY_NOVALUE;
    CHECK(ntqWalk(RTL_REGISTRY_HANDLE, (PCWSTR)key, table, NULL, NULL, FALSE) == STATUS_SUCCESS);
    CHECK(fake.Callbacks == 1 && !fake.Posts);

    fake.ValuePresent = fake.ExpandValue = 1;
    table[0].Flags = 0;
    table[0].Name = (PWSTR)u"Value";
    CHECK(ntqWalk(RTL_REGISTRY_HANDLE, (PCWSTR)key, table, NULL, NULL, FALSE) == STATUS_SUCCESS);
    CHECK(fake.Callbacks == 2 && fake.Posts == 2 && !fake.Copies);
}

static NTSTATUS NTAPI queryEnvironment(PWSTR name, ULONG type, PVOID data, ULONG bytes,
    PVOID context, PVOID entry)
{
    (void)context;
    (void)entry;
    CHECK(fake.Table == CALLER_TABLE && !fake.Posted);
    if (name) {
        ULONG expectedBytes = (regLength(expectedText) + 1) * sizeof(WCHAR);
        CHECK(type == expectedType && bytes == expectedBytes);
        CHECK(data && bytes == expectedBytes && !memcmp(data, expectedText, bytes));
    } else {
        CHECK(!data && !tebReads);
    }
    ++fake.Callbacks;
    return STATUS_SUCCESS;
}

static void environmentQueries(void)
{
    static const WCHAR explicitEnvironment[] = u"NAME=explicit\0";
    static const WCHAR processEnvironment[] = u"OTHER=ignored\0NAME=process\0";
    RTL_QUERY_REGISTRY_TABLE table[4];
    unsigned int i;

    memset(table, 0, sizeof(table));
    table[0].Flags = RTL_QUERY_REGISTRY_NOVALUE;
    table[0].QueryRoutine = table[1].QueryRoutine = queryEnvironment;
    table[1].Name = (PWSTR)u"Value";
    for (i = 0; i < 12; ++i) {
        NTSTATUS status, expectedStatus = STATUS_SUCCESS;
        unsigned int expectedReads = 0, expectedRaises = 0, expectedChars = 0;
        int expectedCallbacks = 2;
        PVOID environment = NULL;

        initCreate(&createCases[1], i == 0);
        fake.ValuePresent = fake.ExpandValue = 1;
        tebReads = environmentReads = faultRead = nativeQueries = environmentRaises = 0;
        fakeTeb = (PUCHAR)&testTeb;
        testTeb.Peb = (PUCHAR)&testPeb;
        testPeb.Parameters = (PUCHAR)&testParameters;
        testParameters.Environment = testEnvironment;
        memcpy(testEnvironment, processEnvironment, sizeof(processEnvironment));
        table[1].Flags = 0;
        memset(&table[2], 0, sizeof(table[2]));
        expectedText = u"%NAME%";
        expectedType = WK_REG_SZ;
        switch (i) {
        case 0:
            expectedCallbacks = 0;
            break;
        case 1:
            environment = (PVOID)explicitEnvironment;
            expectedText = u"explicit";
            break;
        case 2:
            table[1].Flags = RTL_QUERY_REGISTRY_NOEXPAND;
            expectedType = WK_REG_EXPAND_SZ;
            break;
        case 3:
            fake.ExpandText = expectedText = u"literal %%";
            fakeTeb = NULL;
            break;
        case 4:
            table[2] = table[1];
            expectedCallbacks = 3;
            expectedReads = 1;
            expectedChars = CHARS(processEnvironment) + 1;
            expectedText = u"process";
            break;
        case 5:
            testParameters.Environment = NULL;
            expectedReads = 1;
            break;
        case 6:
            memset(testEnvironment, 1, sizeof(testEnvironment));
            expectedReads = 1;
            expectedChars = sizeof(testEnvironment) / sizeof(testEnvironment[0]);
            expectedCallbacks = 1;
            expectedStatus = STATUS_BUFFER_TOO_SMALL;
            break;
        case 7:
            fakeTeb = NULL;
            break;
        case 8:
            testTeb.Peb = NULL;
            break;
        case 9:
            testPeb.Parameters = NULL;
            break;
        case 10:
            faultRead = expectedChars = 3;
            break;
        case 11:
            expectedChars = sizeof(testEnvironment) / sizeof(testEnvironment[0]);
            memset(testEnvironment + CHARS(processEnvironment), 1,
                sizeof(testEnvironment) - CHARS(processEnvironment) * sizeof(WCHAR));
            testEnvironment[expectedChars - 2] = testEnvironment[expectedChars - 1] = 0;
            expectedText = u"process";
            expectedReads = 1;
            break;
        }
        if (i >= 7 && i <= 10) {
            expectedReads = expectedRaises = 1;
            expectedCallbacks = 1;
            expectedStatus = STATUS_ACCESS_VIOLATION;
        }
        status = convertedRegistryQueryValues(&fake.Handle[PORT_HANDLE], table, NULL, environment);
        CHECK(status == expectedStatus);
        CHECK(nativeQueries == (i == 0) && tebReads == expectedReads && environmentReads == expectedChars);
        CHECK(fake.Callbacks == expectedCallbacks && environmentRaises == expectedRaises && !fake.Copies);
    }
}

static void fakeKeyMethods(FAKE_HANDLE *key)
{
    static const char methods[] = "qevwsD";
    const char *method;

    for (method = methods; *method; ++method) fakeKeyCall(key, *method);
}

static NTSTATUS fakeWrapKey(FAKE_HANDLE **key, BOOLEAN fail)
{
    if (!fail) return STATUS_SUCCESS;
    fakeKeyCall(*key, 'X');
    *key = NULL;
    return STATUS_INSUFFICIENT_RESOURCES;
}

static void portKeys(void)
{
    int system, scenario;
    FAKE_HANDLE *key;
    FAKE_KEY_CALL subkey;

    for (system = 0; system <= 1; ++system) {
        for (scenario = 0; scenario < 4; ++scenario) {
            const CREATE_CASE *test = &createCases[scenario == 2 ? 0 : scenario == 3 ? 2 : 1];
            initCreate(test, system);
            fake.CheckDispatch = fake.Port = 1;
            CHECK(fakeRegistryCreate(test, TRUE, &key) == STATUS_SUCCESS);
            CHECK(fakeWrapKey(&key, scenario == 1) ==
                (scenario == 1 ? STATUS_INSUFFICIENT_RESOURCES : STATUS_SUCCESS));
            if (scenario == 1) CHECK(key == NULL);
            else {
                fakeKeyMethods(key);
                subkey.Key = key;
                subkey.Id = CHILD_HANDLE;
                subkey.Operation = 'S';
                if (!system) ++fake.Captured;
                CHECK(fakeDispatch(fakeKeyWork, &subkey) == STATUS_SUCCESS);
                if (!system) ++fake.Released;
                fakeKeyMethods(subkey.Key);
                fakeQueryValues(subkey.Key, scenario != 2);
                fakeKeyCall(subkey.Key, 'X');
                fakeKeyCall(key, 'X');
            }
            CHECK(fake.Handle[PORT_HANDLE].Opened == 1 && fake.Handle[PORT_HANDLE].Closed == 1);
            CHECK(!handleViolations());
        }
    }

    initCreate(&createCases[10], 1);
    key = NULL;
    CHECK(fakeRegistryCreate(fake.Case, TRUE, &key) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(key == NULL && !fake.Count && !handleViolations());

    initCreate(&createCases[1], 0);
    CHECK(fakeRegistryCreate(fake.Case, FALSE, &key) == STATUS_SUCCESS);
    fakeClose(fake.Image);
    CHECK(handleViolations() & IMAGE_CLOSE);
}

static void fakeSweep(void *argument)
{
    (void)argument;
    fakeEvent('T', NULL);
}

static void postedException(void)
{
    CREATE_CASE test = createCases[1];
    WH_CONVERT_EXCEPTION exception = { FALSE, STATUS_SUCCESS };
    BOOLEAN forward;

    test.Failure = 'E';
    initCreate(&test, 0);
    fake.CheckDispatch = fake.Port = 1;
    ++fake.Captured;
    fake.GateHeld = 1;
    CHECK(WhConvertedCreate(&fakeOps, 0x0351, &test, TRUE, &forward, &exception) == TEST_ERROR);
    fake.GateHeld = 0;
    ++fake.Released;
    CHECK(exception.Raised && exception.Code == TEST_INVALID_OWNER);
    CHECK(fake.Owner == SYSTEM_TABLE && fake.Group == SYSTEM_TABLE && fake.Level == -1);
    CHECK(!forward && !fake.Recorded && !fake.StableKey && !fake.References);
    CHECK(fake.Posts == 1 && fake.Completions == 1 && !fake.Posted);
    CHECK(fake.OwnerAtCompletion == SYSTEM_TABLE);
    CHECK(!handleViolations());
    fake.Exception.Raised = FALSE;
    CHECK(fakeDispatch(fakeSweep, NULL) == STATUS_SUCCESS);
    CHECK(fake.Completions == 2 && !fake.GateHeld);
}

static void subjects(void)
{
    int level;
    FAKE_HANDLE *unused;

    for (level = -1; level <= 2; ++level) {
        initCreate(&createCases[1], 0);
        fake.CheckDispatch = 1;
        fake.CallerLevel = level;
        fake.CallerOwner += level + 1;
        fake.CallerGroup += level + 1;
        fake.RequestedOwner = fake.CallerOwner;
        CHECK(fakeRegistryCreate(fake.Case, FALSE, &unused) == STATUS_SUCCESS);
        CHECK(fake.Captured == 1 && fake.Released == 1);
        CHECK(fakeDispatch(fakeSweep, NULL) == STATUS_SUCCESS);
        CHECK(!handleViolations());
    }

    initCreate(&createCases[1], 0);
    fake.CheckDispatch = fake.OldSubject = 1;
    CHECK(fakeRegistryCreate(fake.Case, FALSE, &unused) == STATUS_SUCCESS);
    CHECK(handleViolations() == WRONG_SUBJECT);

    initCreate(&createCases[1], 0);
    fake.CheckDispatch = 1;
    fake.RequestedOwner = 999;
    CHECK(fakeRegistryCreate(fake.Case, FALSE, &unused) == TEST_INVALID_OWNER);
    CHECK(!fake.Recorded && !fake.StableKey && !handleViolations());

    initCreate(&createCases[1], 0);
    fake.CheckDispatch = fake.MissingName = 1;
    CHECK(!NT_SUCCESS(fakeRegistryCreate(fake.Case, FALSE, &unused)));
    CHECK(!fake.Count && !fake.Recorded && !fake.StableKey && !fake.Captured && !fake.Released);
}

static NTSTATUS fakeCopyInputs(WCHAR *source, ULONG chars, int change, int invalid, int failure, int oldRoute)
{
    WCHAR *name = regAlloc(chars * sizeof(WCHAR));
    int *descriptor = NULL, *qos = NULL;
    NTSTATUS status = TEST_ERROR;
    FAKE_HANDLE *unused;
    BOOLEAN eligible = oldRoute && WhVolatileServicesChild(0x0351, source, chars, REG_OPTION_VOLATILE);

    if (!name) return status;
    if (change) source[CHARS(CURRENT) - 2] = 'X';
    memcpy(name, source, chars * sizeof(WCHAR));
    if (!oldRoute) eligible = WhVolatileServicesChild(0x0351, name, chars, REG_OPTION_VOLATILE);
    if (!eligible) {
        CHECK(name[CHARS(CURRENT) - 2] == 'X');
        source[CHARS(CURRENT) - 2] = 's';
        CHECK(name[CHARS(CURRENT) - 2] == 'X');
        fakeEvent('B', NULL); /* Native forwarding uses these copied bytes. */
        status = STATUS_SUCCESS;
    } else if (!invalid) {
        descriptor = regAlloc(sizeof(*descriptor));
        if (descriptor && !failure) qos = regAlloc(sizeof(*qos));
        if (qos) status = fakeRegistryCreate(fake.Case, FALSE, &unused);
    } else status = (NTSTATUS)0xc0000079L; /* STATUS_INVALID_SECURITY_DESCR */
    regFree(qos);
    regFree(descriptor);
    regFree(name);
    return status;
}

static void copies(void)
{
    WCHAR source[] = CURRENT u"Alias";

    initCreate(&createCases[1], 0);
    CHECK(MATCH(0x0351, source, REG_OPTION_VOLATILE));
    CHECK(fakeCopyInputs(source, CHARS(source), 1, 0, 0, 0) == STATUS_SUCCESS);
    CHECK(fake.Count == 1 && fake.Event[0].Op == 'B' && !fake.Copies);
    memcpy(source, CURRENT u"Alias", sizeof(source));
    CHECK(fakeCopyInputs(source, CHARS(source), 0, 1, 0, 0) == (NTSTATUS)0xc0000079L);
    CHECK(fake.Count == 1 && !fake.Copies);
    CHECK(fakeCopyInputs(source, CHARS(source), 0, 0, 1, 0) == TEST_ERROR);
    CHECK(fake.Count == 1 && !fake.Copies);

    initCreate(&createCases[1], 0);
    fake.CheckDispatch = 1;
    CHECK(fakeCopyInputs(source, CHARS(source), 0, 0, 0, 0) == STATUS_SUCCESS);
    CHECK(!handleViolations());
    initCreate(&createCases[3], 0);
    fake.CheckDispatch = 1;
    CHECK(fakeCopyInputs(source, CHARS(source), 0, 0, 0, 0) == TEST_ERROR);
    CHECK(!handleViolations());

    initCreate(&createCases[1], 0);
    fake.CheckDispatch = 1;
    CHECK(fakeCopyInputs(source, CHARS(source), 1, 0, 0, 1) == STATUS_SUCCESS);
    CHECK(fake.Count > 1 && fake.Event[0].Op == 'P' && fake.Recorded && !fake.Copies);
}

/* Check the production routing as well as the model's callbacks. */
static void checkRoutes(const char *path, const char *route, const char *bridge,
                        const char *const *work, unsigned int count)
{
    unsigned int mentions[3] = {0, 0, 0}, routed[3] = {0, 0, 0}, workerCalls = 0;
    unsigned int i, bridges = 0;
    char line[512];
    FILE *source = fopen(path + 4, "r");

    if (!source) source = fopen(path, "r");
    CHECK(source != NULL);
    if (!source) return;
    while (fgets(line, sizeof(line), source)) {
        const char *call = strstr(line, route);
        if (strstr(line, bridge)) ++bridges;
        if (strstr(line, "whConvertedFinishWork(request);")) ++workerCalls;
        for (i = 0; i < count; ++i) {
            const char *name = strstr(line, work[i]);
            if (!name) continue;
            ++mentions[i];
            if (call && name == call + strlen(route)) ++routed[i];
        }
    }
    CHECK(!ferror(source));
    fclose(source);
    CHECK(bridges == 1);
    for (i = 0; i < count; ++i) {
        if (!strcmp(work[i], "whConvertedFinishWork"))
            CHECK(mentions[i] == 3 && routed[i] == 1 && workerCalls == 1);
        else if (!strcmp(work[i], "convertedForgetWork")) CHECK(mentions[i] == 3 && routed[i] == 2);
        else CHECK(mentions[i] == 2 && routed[i] == 1);
    }
}

static void hostKeyCallSites(void)
{
    const char *host[] = { "convertedRecordWork", "convertedForgetWork", "convertedSweepWork" };
    const char *flow[] = { "whConvertedCreateWork", "whConvertedFinishWork", "whConvertedOpenSystemWork" };
    const char *query[] = { "convertedOpenBase" };

    checkRoutes("src/host/hreg.c", "convertedInSystem(", "return WhInSystem(&convertedOps, routine, argument, exception);",
        host, sizeof(host) / sizeof(host[0]));
    checkRoutes("src/host/hvolatile.h", "WhInSystem(ops, ", "ops->Post(routine, argument, exception)",
        flow, sizeof(flow) / sizeof(flow[0]));
    checkRoutes("src/host/hreg.c", "#define regOpenRelative ",
        "*result = (HANDLE)path;",
        query, sizeof(query) / sizeof(query[0]));
}

/* Split a post at the enqueue, wake and completion wait so multiple
 * posters can be in flight while the worker drains the queue. */
typedef struct QUEUE_REQUEST {
    struct QUEUE_REQUEST *Next;
    int Done;
} QUEUE_REQUEST;

typedef struct {
    QUEUE_REQUEST *Head, *Tail;
    int Work, Running;
} REQUEST_QUEUE;

static void enqueueRequest(REQUEST_QUEUE *queue, QUEUE_REQUEST *request)
{
    request->Next = NULL;
    request->Done = 0;
    if (queue->Tail) queue->Tail->Next = request;
    else queue->Head = request;
    queue->Tail = request;
}

static QUEUE_REQUEST *drainRequest(REQUEST_QUEUE *queue)
{
    QUEUE_REQUEST *request;

    if (!queue->Running) {
        if (!queue->Work) return NULL;
        queue->Work = 0;
        queue->Running = 1;
    }
    request = queue->Head;
    if (request) {
        queue->Head = request->Next;
        if (!queue->Head) queue->Tail = NULL;
        ++request->Done;
    } else queue->Running = 0;
    return request;
}

static void requestPosting(void)
{
    REQUEST_QUEUE queue = { NULL, NULL, 0, 0 };
    QUEUE_REQUEST first, second, third, fourth;

    enqueueRequest(&queue, &first);
    CHECK(!drainRequest(&queue) && !first.Done);
    enqueueRequest(&queue, &second);
    /* The second poster signals before the first, but FIFO is enqueue order. */
    queue.Work = 1;
    CHECK(drainRequest(&queue) == &first && first.Done == 1 && !second.Done);
    queue.Work = 1; /* The first poster now signals its already finished work. */
    enqueueRequest(&queue, &third);
    queue.Work = 1; /* Coalesces with the first poster's signal. */
    CHECK(drainRequest(&queue) == &second && second.Done == 1 && !third.Done);
    CHECK(drainRequest(&queue) == &third && third.Done == 1);
    CHECK(!drainRequest(&queue) && !queue.Head && !queue.Tail);
    CHECK(!drainRequest(&queue) && !queue.Work && !queue.Running);
    enqueueRequest(&queue, &fourth);
    queue.Work = 1;
    CHECK(drainRequest(&queue) == &fourth && fourth.Done == 1);
    CHECK(!drainRequest(&queue));
    CHECK(first.Done == 1 && second.Done == 1 && third.Done == 1 && fourth.Done == 1);
}

static void hostConversionLocks(void)
{
    char line[512];
    unsigned int queued = 0, dequeued = 0, waits = 0, completions = 0;
    int oldLock = 0, base = 0, baseProbe = 0, subkeyAccess = 0, workerGuard = 0;
    FILE *source = fopen("host/hreg.c", "r");

    if (!source) source = fopen("src/host/hreg.c", "r");
    CHECK(source != NULL);
    if (!source) return;
    while (fgets(line, sizeof(line), source)) {
        if (strstr(line, "KMUTEX") || strstr(line, "KeInitializeMutex") || strstr(line, "KeReleaseMutex"))
            oldLock = 1;
        if (strstr(line, "InsertTailList(&convertedRequests, &request.Link)")) ++queued;
        if (strstr(line, "RemoveHeadList(&convertedRequests)")) ++dequeued;
        if (strstr(line, "WhWaitForSingleObject(&request.Done, Executive, KernelMode, FALSE, NULL)")) ++waits;
        if (strstr(line, "KeSetEvent(&request->Done, IO_NO_INCREMENT, FALSE)")) ++completions;
        if (strstr(line, "static NTSTATUS convertedOpenBase(")) base = 1;
        if (base && (strstr(line, "WhKeyQuery") || strstr(line, "ZwQueryKey"))) ++baseProbe;
        if (line[0] == '}') base = 0;
        if (strstr(line, "#define NTQ_SUBKEY_ACCESS MAXIMUM_ALLOWED")) ++subkeyAccess;
        if (strstr(line, "WhCompleteRequest(convertedRun, request->Routine")) ++workerGuard;
    }
    CHECK(!ferror(source));
    fclose(source);
    CHECK(!oldLock);
    CHECK(queued == 1 && dequeued == 1);
    CHECK(waits == 1 && completions == 1);
    CHECK(!baseProbe && subkeyAccess == 1 && workerGuard == 1);
}

int main(void)
{
    names();
    convertedNames();
    leaves();
    lists();
    listPositions();
    unicodeLeaves();
    creating();
    oldFlow();
    hostKeyRouting();
    hostKeyCallSites();
    hostConversionLocks();
    requestPosting();
    portKeys();
    queryBorrowedBase();
    environmentQueries();
    postedException();
    subjects();
    copies();
    printf("%s: %d volatile Services key checks, %d failures\n",
        failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
