/* Host test of the stage-2 objects, handles, names, callback objects and
 * debug formatting (src/kernel/vxd_obj.c; design record 0004, section 3.4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_host.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#ifndef STATUS_BUFFER_TOO_SMALL
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023L)
#endif
static long blocksOut;
static char debugText[1024];
static int keysClosed;

ULONG WkPlatDisable(VOID) { return 0; }
VOID WkPlatRestore(ULONG t) { (void)t; }
VOID WkPlatDebug(PCSTR text) { strncat(debugText, text, sizeof(debugText) - strlen(debugText) - 1); }
VOID WkRegCloseKey(ULONG_PTR value) { (void)value; ++keysClosed; }
PVOID WkPoolAllocate(SIZE_T n) { ++blocksOut; return calloc(1, n); }
VOID WkPoolFree(PVOID p) { if (p) { --blocksOut; free(p); } }

static PVOID find(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkObjectExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: export %s missing\n", name);
    exit(1);
}

static void init(UNICODE_STRING *s, const char *text, WCHAR *buffer)
{
    size_t i;
    for (i = 0; text[i]; ++i) buffer[i] = (WCHAR)text[i];
    buffer[i] = 0;
    s->Buffer = buffer;
    s->Length = (USHORT)(i * 2);
    s->MaximumLength = (USHORT)(i * 2 + 2);
}

static int removed;
static VOID onRemove(PVOID body) { (void)body; ++removed; }

static int notified;
static PVOID lastContext, lastA1;
static VOID onNotify(PVOID context, PVOID a1, PVOID a2) { (void)a2; ++notified; lastContext = context; lastA1 = a1; }

/* KBUGCHECK_CALLBACK_RECORD as the DDK lays it out. */
typedef struct {
    LIST_ENTRY Entry;
    VOID (*CallbackRoutine)(PVOID, ULONG);
    PVOID Buffer;
    ULONG Length;
    PUCHAR Component;
    ULONG_PTR Checksum;
    UCHAR State;
} BUGCHECK_RECORD;
typedef BOOLEAN (*REGISTER_BUGCHECK)(BUGCHECK_RECORD *, VOID (*)(PVOID, ULONG), PVOID, ULONG, PUCHAR);
typedef BOOLEAN (*DEREGISTER_BUGCHECK)(BUGCHECK_RECORD *);
static int bugCalls[3];
static ULONG bugLength[3];
static int crashOrder[3], crashCount;
static VOID onBugCheck(PVOID buffer, ULONG length)
{
    int i = *(int *)buffer;
    ++bugCalls[i];
    bugLength[i] = length;
    if (crashCount < 3) crashOrder[crashCount++] = i;
    CHECK(strstr(debugText, "WINWDM: KeBugCheckEx ") != NULL);
}

static void format(char *out, size_t size, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    WkFormat(out, (ULONG)size, fmt, a);
    va_end(a);
}

static int sameName(const char *a, const char *b) { return !strcmp(a, b); }

static ULONG xpDebug(ULONG level, PCSTR format, ...)
{
    typedef ULONG (NTAPI *PRINT)(ULONG, ULONG, PCSTR, va_list);
    PRINT print = (PRINT)WkVxdXpDebugLookup("vDbgPrintEx", sameName);
    ULONG result;
    va_list args;
    va_start(args, format);
    result = print(77, level, format, args);
    va_end(args);
    return result;
}

static void testXpDebug(void)
{
    char longText[300];
    memset(longText, 'x', sizeof(longText) - 1);
    longText[sizeof(longText) - 1] = 0;
    debugText[0] = 0;
    CHECK(xpDebug(1, "filtered %u", 3U) == 0 && debugText[0] == 0);
    CHECK(xpDebug(32, "filtered explicit mask") == 0 && debugText[0] == 0);
    CHECK(xpDebug(0, "%s %lu", "error", 7UL) == 0 && !strcmp(debugText, "error 7"));
    debugText[0] = 0;
    CHECK(xpDebug(33, "%s", longText) == 0 && strlen(debugText) == 255);
    debugText[0] = 0;
    CHECK(!WkVxdXpDebugLookup("DbgBreakPointWithStatus", sameName) && debugText[0] == 0);
}

int main(void)
{
    typedef LONG_PTR (*OBF)(PVOID);
    typedef NTSTATUS (*BYHANDLE)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, PVOID);
    typedef NTSTATUS (*CLOSE)(HANDLE);
    typedef NTSTATUS (*CREATECB)(PCALLBACK_OBJECT *, POBJECT_ATTRIBUTES, BOOLEAN, BOOLEAN);
    typedef PVOID (*REGCB)(PCALLBACK_OBJECT, PCALLBACK_FUNCTION, PVOID);
    typedef VOID (*UNREGCB)(PVOID);
    typedef VOID (*NOTIFYCB)(PCALLBACK_OBJECT, PVOID, PVOID);
    PVOID obj, got = NULL;
    HANDLE h, k;
    UCHAR kind;
    ULONG_PTR value;
    char out[256];
    int local = 0;

    /* Objects: references, removal, and addresses without a header. */
    obj = WkObjectCreate(40, WK_OBJECT_DEVICE, onRemove);
    CHECK(obj && WkObjectIs(obj, WK_OBJECT_DEVICE) && WkObjectIs(obj, 0) && !WkObjectIs(obj, WK_OBJECT_FILE));
    CHECK(((OBF)find("ObfReferenceObject"))(obj) == 2);
    CHECK(((OBF)find("ObfDereferenceObject"))(obj) == 1);
    CHECK(!removed);
    CHECK(!WkObjectIs(&local, 0));
    ((OBF)find("ObfReferenceObject"))(&local);      /* ignored */
    ((OBF)find("ObfDereferenceObject"))(&local);

    /* Handles: objects and keys, lookup by kind, ZwClose releases each. */
    h = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)obj);
    WkObjectReference(obj);
    k = WkHandleCreate(WK_HANDLE_KEY, 0x1234);
    CHECK(h && k && h != k);
    CHECK(WkHandleLookup(h, WK_HANDLE_OBJECT, &value) && value == (ULONG_PTR)obj);
    CHECK(!WkHandleLookup(h, WK_HANDLE_KEY, &value));
    CHECK(!WkHandleLookup((HANDLE)(ULONG_PTR)3, 0, &value));
    CHECK(!WkHandleLookup((HANDLE)(ULONG_PTR)(4 * 600), 0, &value));
    CHECK(((BYHANDLE)find("ObReferenceObjectByHandle"))(h, 0, NULL, KernelMode, &got, NULL) == STATUS_SUCCESS && got == obj);
    WkObjectDereference(got);
    CHECK(((BYHANDLE)find("ObReferenceObjectByHandle"))(k, 0, NULL, KernelMode, &got, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CLOSE)find("ZwClose"))(k) == STATUS_SUCCESS && keysClosed == 1);
    CHECK(((CLOSE)find("ZwClose"))(k) == STATUS_INVALID_HANDLE);
    CHECK(((CLOSE)find("ZwClose"))(h) == STATUS_SUCCESS && !removed);
    CHECK(!WkHandleRemove(h, &kind, &value));
    WkObjectDereference(obj);
    CHECK(removed == 1);
    {
        int i, made = 0;
        HANDLE all[520];
        for (i = 0; i < 520; ++i) { all[i] = WkHandleCreate(WK_HANDLE_KEY, (ULONG_PTR)i + 1); if (all[i]) ++made; }
        CHECK(made == 512);
        for (i = 0; i < 520; ++i) if (all[i]) WkHandleRemove(all[i], &kind, &value);
    }

    /* Names: devices, links through \DosDevices and \??, case, collisions. */
    {
        WCHAR b1[64], b2[64], b3[64], b4[64], b5[64];
        UNICODE_STRING dev, link, query, mixed, chain;
        DEVICE_OBJECT device;
        init(&dev, "\\Device\\Rdcu0", b1);
        init(&link, "\\DosDevices\\RDCU0", b2);
        init(&query, "\\??\\rdcu0", b3);
        init(&mixed, "\\device\\RDCU0", b4);
        init(&chain, "\\??\\Second", b5);
        CHECK(WkNameInsert(&dev, WK_NAME_DEVICE, &device) == STATUS_SUCCESS);
        CHECK(WkNameInsert(&mixed, WK_NAME_DEVICE, &device) == STATUS_OBJECT_NAME_COLLISION);
        CHECK(WkNameResolve(&mixed) == &device);
        CHECK(WkNameInsert(&link, WK_NAME_LINK, &dev) == STATUS_SUCCESS);
        CHECK(WkNameResolve(&query) == &device);
        CHECK(WkNameInsert(&chain, WK_NAME_LINK, &link) == STATUS_SUCCESS);
        CHECK(WkNameResolve(&chain) == &device);
        CHECK(WkNameInsert(&query, WK_NAME_LINK, &dev) == STATUS_OBJECT_NAME_COLLISION);
        CHECK(WkNameRemove(&query, WK_NAME_LINK));
        CHECK(WkNameResolve(&chain) == NULL);
        CHECK(!WkNameRemove(&query, WK_NAME_LINK));
        CHECK(WkNameRemove(&chain, WK_NAME_LINK));
        CHECK(WkNameRemove(&dev, WK_NAME_DEVICE));
        CHECK(WkNameResolve(&dev) == NULL);
    }

    /* Callback objects: the two NT makes at boot, open, register, notify. */
    {
        WCHAR b[64];
        UNICODE_STRING name;
        OBJECT_ATTRIBUTES oa;
        PCALLBACK_OBJECT power = WkObjectCallbacks(), opened = NULL, single = NULL;
        PVOID r1, r2;
        memset(&oa, 0, sizeof(oa));
        oa.ObjectName = &name;
        init(&name, "\\Callback\\PowerState", b);
        CHECK(power != NULL);
        CHECK(((CREATECB)find("ExCreateCallback"))(&opened, &oa, FALSE, TRUE) == STATUS_SUCCESS && opened == power);
        r1 = ((REGCB)find("ExRegisterCallback"))(opened, onNotify, (PVOID)1);
        r2 = ((REGCB)find("ExRegisterCallback"))(opened, onNotify, (PVOID)2);
        CHECK(r1 && r2);
        WkObjectNotifyPowerState((PVOID)7, NULL);
        CHECK(notified == 2 && lastContext == (PVOID)2 && lastA1 == (PVOID)7);
        ((UNREGCB)find("ExUnregisterCallback"))(r2);
        ((NOTIFYCB)find("ExNotifyCallback"))(opened, (PVOID)8, NULL);
        CHECK(notified == 3 && lastContext == (PVOID)1);
        ((UNREGCB)find("ExUnregisterCallback"))(r1);
        WkObjectDereference(opened);
        init(&name, "\\Callback\\Missing", b);
        CHECK(((CREATECB)find("ExCreateCallback"))(&single, &oa, FALSE, FALSE) == STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(((CREATECB)find("ExCreateCallback"))(&single, &oa, TRUE, FALSE) == STATUS_SUCCESS);
        r1 = ((REGCB)find("ExRegisterCallback"))(single, onNotify, NULL);
        CHECK(r1 && !((REGCB)find("ExRegisterCallback"))(single, onNotify, NULL));
        ((UNREGCB)find("ExUnregisterCallback"))(r1);
        WkObjectDereference(single);
        CHECK(((CREATECB)find("ExCreateCallback"))(&single, &oa, FALSE, FALSE) == STATUS_OBJECT_NAME_NOT_FOUND);
    }

    /* Formatting. */
    {
        WCHAR wb[16];
        UNICODE_STRING us;
        ANSI_STRING as;
        init(&us, "Hub", wb);
        as.Buffer = (PCHAR)"ansiX"; as.Length = 4; as.MaximumLength = 5;
        format(out, sizeof(out), "%d|%5d|%-4d|%05d|%u|%x|%08X|%c|%s|%.2s|%S|%wZ|%Z|%%|%I64x|%I64d|%lld|%o",
            -12, 34, 7, -42, 4000000000u, 0xbeef, 0xabcu, 'q', "str", "abc", wb, &us, &as,
            0x123456789aULL, -9000000000LL, 1234567890123LL, 8);
        CHECK(!strcmp(out, "-12|   34|7   |-0042|4000000000|beef|00000ABC|q|str|ab|Hub|Hub|ansi|%|123456789a|-9000000000|1234567890123|10"));
        format(out, 8, "%s", "truncated text");
        CHECK(!strcmp(out, "truncat"));
        format(out, sizeof(out), "%s|%wZ", (char *)NULL, (PUNICODE_STRING)NULL);
        CHECK(!strcmp(out, "(null)|(null)"));
        debugText[0] = 0;
        testXpDebug();
        ((ULONG (*)(PCSTR, ...))find("DbgPrint"))("rdcu: %s %d\n", "start", 3);
        CHECK(!strcmp(debugText, "rdcu: start 3\n"));
        debugText[0] = 0;
        ((VOID (*)(PVOID, PVOID, ULONG, PCHAR))find("RtlAssert"))("x != 0", "a.c", 42, NULL);
        CHECK(!strcmp(debugText, "WINWDM: assertion failed: x != 0 at a.c:42\r\n"));
        CHECK(WkVxdNumberProcessors == 1);
        {
            typedef BOOLEAN (*RAISE_INFO)(NTSTATUS, PUNICODE_STRING, PVOID);
            RAISE_INFO raise = (RAISE_INFO)find("IoRaiseInformationalHardError");
            debugText[0] = 0;
            CHECK(!raise((NTSTATUS)0xc0000001, &us, NULL));
            CHECK(!strcmp(debugText, "WINWDM: hard error C0000001 Hub\r\n"));
            debugText[0] = 0;
            CHECK(!raise((NTSTATUS)0xc0000001, NULL, NULL));
            CHECK(!strcmp(debugText, "WINWDM: hard error C0000001\r\n"));
        }
    }

    /* Directories: names of their own, gone with the last handle, or with
     * ZwMakeTemporaryObject and the last handle for a permanent one. */
    {
        typedef NTSTATUS (*CREATEDIR)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
        typedef NTSTATUS (*BYHANDLE)(HANDLE);
        CREATEDIR create = (CREATEDIR)find("ZwCreateDirectoryObject");
        BYHANDLE temporary = (BYHANDLE)find("ZwMakeTemporaryObject"), close = (BYHANDLE)find("ZwClose");
        WCHAR b[64];
        UNICODE_STRING name;
        OBJECT_ATTRIBUTES oa;
        HANDLE h, again, inner;
        long before;
        memset(&oa, 0, sizeof(oa));
        oa.ObjectName = &name;
        init(&name, "\\Device", b);
        CHECK(create(&h, 0, &oa) == STATUS_OBJECT_NAME_COLLISION && !h);      /* NT's own directories are there */
        before = blocksOut;
        oa.Attributes = OBJ_OPENIF;
        CHECK(create(&h, 0, &oa) == STATUS_OBJECT_NAME_EXISTS && h && close(h) == STATUS_SUCCESS);
        oa.Attributes = 0;
        init(&name, "\\Device\\Harddisk0", b);
        CHECK(create(&h, 0, &oa) == STATUS_SUCCESS && h);
        CHECK(create(&again, 0, &oa) == STATUS_OBJECT_NAME_COLLISION);
        /* Relative to it, and with a parent that is not there. */
        oa.RootDirectory = h;
        init(&name, "Inner", b);
        CHECK(create(&inner, 0, &oa) == STATUS_SUCCESS);
        oa.RootDirectory = NULL;
        init(&name, "\\Device\\Harddisk0\\Inner", b);
        CHECK(create(&again, 0, &oa) == STATUS_OBJECT_NAME_COLLISION);
        CHECK(close(inner) == STATUS_SUCCESS && create(&inner, 0, &oa) == STATUS_SUCCESS && close(inner) == STATUS_SUCCESS);
        init(&name, "\\Device\\None\\Inner", b);
        CHECK(create(&again, 0, &oa) == STATUS_OBJECT_PATH_NOT_FOUND);
        init(&name, "Relative", b);
        CHECK(create(&again, 0, &oa) == STATUS_OBJECT_PATH_SYNTAX_BAD);
        oa.RootDirectory = (HANDLE)(ULONG_PTR)0x7f4;
        CHECK(create(&again, 0, &oa) == STATUS_INVALID_HANDLE);
        oa.RootDirectory = NULL;
        /* Another kind of object's name. */
        init(&name, "\\Callback\\PowerState", b);
        oa.Attributes = OBJ_OPENIF;
        CHECK(create(&again, 0, &oa) == STATUS_OBJECT_TYPE_MISMATCH);
        oa.Attributes = 0;
        CHECK(close(h) == STATUS_SUCCESS && blocksOut == before);
        /* Permanent: there after its last handle; temporary again, gone with it. */
        init(&name, "\\Keep", b);
        oa.Attributes = OBJ_PERMANENT;
        CHECK(create(&h, 0, &oa) == STATUS_SUCCESS && close(h) == STATUS_SUCCESS && blocksOut > before);
        CHECK(create(&h, 0, &oa) == STATUS_OBJECT_NAME_COLLISION);
        oa.Attributes = OBJ_OPENIF;
        CHECK(create(&h, 0, &oa) == STATUS_OBJECT_NAME_EXISTS && temporary(h) == STATUS_SUCCESS && temporary(h) == STATUS_SUCCESS);
        CHECK(close(h) == STATUS_SUCCESS && blocksOut == before);
        CHECK(temporary(h) == STATUS_INVALID_HANDLE);
        /* Without a name: the handle alone. */
        CHECK(create(&h, 0, NULL) == STATUS_SUCCESS && close(h) == STATUS_SUCCESS && blocksOut == before);
        blocksOut -= 6 * 4;            /* NT's own six stay too */
    }

    /* Symbolic links opened by name (WDM 1.20): the target as it was at the
     * open, kept while the handle is; NT's two length rules of the query;
     * a name of another kind, or none, refused. */
    {
        typedef NTSTATUS (*OPEN_LINK)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
        typedef NTSTATUS (*QUERY_LINK)(HANDLE, PUNICODE_STRING, PULONG);
        typedef NTSTATUS (*ZCLOSE)(HANDLE);
        typedef NTSTATUS (*GET_SECURITY)(PVOID, PVOID *, PBOOLEAN);
        typedef VOID (*RELEASE_SECURITY)(PVOID, BOOLEAN);
        OPEN_LINK open = (OPEN_LINK)find("ZwOpenSymbolicLinkObject");
        QUERY_LINK query = (QUERY_LINK)find("ZwQuerySymbolicLinkObject");
        ZCLOSE zclose = (ZCLOSE)find("ZwClose");
        WCHAR b1[40], b2[40], b3[40], out[40];
        UNICODE_STRING link, target, other, result;
        OBJECT_ATTRIBUTES oa;
        HANDLE h = NULL;
        ULONG needed = 0;
        long before = blocksOut;
        PVOID sd = (PVOID)1;
        BOOLEAN allocated = TRUE;
        init(&link, "\\DosDevices\\WKLINK1", b1);
        init(&target, "\\Device\\WkLink0", b2);
        init(&other, "\\Device\\WkLinkDev", b3);
        CHECK(WkNameInsert(&link, WK_NAME_LINK, &target) == STATUS_SUCCESS);
        memset(&oa, 0, sizeof(oa));
        oa.Length = sizeof(oa);
        oa.ObjectName = &link;
        CHECK(open(&h, 0, &oa) == STATUS_SUCCESS && h);
        CHECK(WkNameRemove(&link, WK_NAME_LINK));          /* the name goes; the object stays */
        result.Buffer = out;
        result.Length = 0;
        result.MaximumLength = target.Length;               /* the characters alone */
        memset(out, 0xee, sizeof(out));
        CHECK(query(h, &result, NULL) == STATUS_SUCCESS && result.Length == target.Length &&
              !memcmp(out, b2, target.Length) && out[target.Length / 2] == 0xeeee);
        CHECK(query(h, &result, &needed) == STATUS_BUFFER_TOO_SMALL && needed == target.Length + 2u);
        result.MaximumLength = (USHORT)(target.Length + 2);
        needed = 0;
        CHECK(query(h, &result, &needed) == STATUS_SUCCESS && needed == target.Length + 2u && out[target.Length / 2] == 0);
        result.MaximumLength = 2;
        CHECK(query(h, &result, NULL) == STATUS_BUFFER_TOO_SMALL);
        CHECK(zclose(h) == STATUS_SUCCESS && query(h, &result, NULL) == STATUS_INVALID_HANDLE);
        CHECK(open(&h, 0, &oa) == STATUS_OBJECT_NAME_NOT_FOUND && !h);
        CHECK(WkNameInsert(&other, WK_NAME_DEVICE, (PVOID)&oa) == STATUS_SUCCESS);
        oa.ObjectName = &other;
        CHECK(open(&h, 0, &oa) == STATUS_OBJECT_TYPE_MISMATCH && !h);
        CHECK(WkNameRemove(&other, WK_NAME_DEVICE));
        CHECK(blocksOut == before);
        /* No object has security here. */
        CHECK(((GET_SECURITY)find("ObGetObjectSecurity"))(&oa, &sd, &allocated) == STATUS_SUCCESS && !sd && !allocated);
        ((RELEASE_SECURITY)find("ObReleaseObjectSecurity"))(sd, allocated);
    }

    /* One processor's bit; a hard error to the debug port, not queued. */
    {
        static WCHAR text[] = { 'D', 'i', 's', 'k', 0x4e2d, 0 };
        UNICODE_STRING s;
        s.Buffer = text; s.Length = 10; s.MaximumLength = 12;
        CHECK(((ULONG_PTR (*)(VOID))find("KeQueryActiveProcessors"))() == 1);
        debugText[0] = 0;
        CHECK(!((BOOLEAN (*)(NTSTATUS, PUNICODE_STRING, PVOID))find("IoRaiseInformationalHardError"))((NTSTATUS)0xc0000185L, &s, NULL));
        CHECK(!strcmp(debugText, "WINWDM: hard error C0000185 Disk?\r\n"));
        debugText[0] = 0;
        CHECK(!((BOOLEAN (*)(NTSTATUS, PUNICODE_STRING, PVOID))find("IoRaiseInformationalHardError"))((NTSTATUS)0xc0000185L, NULL, NULL));
        CHECK(!strcmp(debugText, "WINWDM: hard error C0000185\r\n"));
    }

    /* Bug check callbacks: registered once each, removed once, called by
     * KeBugCheckEx in the order registered after its line (the host build
     * returns where the VxD stops), a record overwritten since passed over. */
    {
        static int ids[3] = { 0, 1, 2 };
        static UCHAR component[] = "WKTEST";
        REGISTER_BUGCHECK reg = (REGISTER_BUGCHECK)find("KeRegisterBugCheckCallback");
        DEREGISTER_BUGCHECK dereg = (DEREGISTER_BUGCHECK)find("KeDeregisterBugCheckCallback");
        BUGCHECK_RECORD r[3];
        memset(r, 0, sizeof(r));
        CHECK(reg(&r[0], onBugCheck, &ids[0], 10, component) && r[0].State == 1);
        CHECK(!reg(&r[0], onBugCheck, &ids[0], 10, component));
        CHECK(reg(&r[1], onBugCheck, &ids[1], 11, component) && reg(&r[2], onBugCheck, &ids[2], 12, component));
        CHECK(dereg(&r[1]) && r[1].State == 0 && !dereg(&r[1]));
        r[2].Length = 99;              /* overwritten: its checksum no longer agrees */
        debugText[0] = 0;
        ((VOID (*)(ULONG, ULONG_PTR, ULONG_PTR, ULONG_PTR, ULONG_PTR))find("KeBugCheckEx"))(0x7f, 1, 2, 3, 4);
        CHECK(strstr(debugText, "KeBugCheckEx 0000007F") != NULL);
        CHECK(bugCalls[0] == 1 && bugLength[0] == 10 && r[0].State == 3);
        CHECK(!bugCalls[1] && !bugCalls[2] && r[2].State == 1);
        CHECK(!dereg(&r[0]) && dereg(&r[2]));     /* finished is no longer inserted */
        CHECK(reg(&r[2], onBugCheck, &ids[2], 12, component));
        CHECK(reg(&r[1], onBugCheck, &ids[1], 11, component));
        debugText[0] = 0;
        ((VOID (*)(ULONG))find("KeBugCheck"))(0x80);
        CHECK(strstr(debugText, "KeBugCheckEx 00000080 00000000 00000000 00000000 00000000") != NULL);
        CHECK(bugCalls[0] == 1 && bugCalls[1] == 1 && bugLength[1] == 11 && r[1].State == 3);
        CHECK(crashCount == 3 && crashOrder[0] == 0 && crashOrder[1] == 2 && crashOrder[2] == 1);
    }

    CHECK(blocksOut == 8);             /* the two boot callback objects stay: object, name, entry, entry name */
    if (failures) {
        printf("FAIL: %d of %d object checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d object checks: references and removal, handles of both kinds and their table's limit, "
           "names and links with both DOS prefixes, directories, callback objects, DbgPrint formats, bug check "
           "callbacks, symbolic links opened and queried, no object security, the active processors, informational hard errors.\n", checks);
    return 0;
}
