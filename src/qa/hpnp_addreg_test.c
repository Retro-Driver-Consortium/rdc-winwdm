/* The host's replay of a template into a node's keys, with the no-clobber
 * markers (design record 0188, section 3.3): copyTree, openPath,
 * WhOpenAddReg, WhApplyAddReg and interfaceAddReg of hpnp.c, extracted by
 * hpnp_addreg_test.py, over a registry kept in memory whose calls can be
 * made to answer with any status, or to run something in between.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTAPI
#define CONST const
#define TRUE 1
#define FALSE 0
#define PagedPool 1
#define KEY_ALL_ACCESS 0xF003F
#define NT_SUCCESS(status) ((NTSTATUS)(status) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#define STATUS_NO_MORE_ENTRIES ((NTSTATUS)0x8000001A)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xC0000035)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xC000003A)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BB)
#define STATUS_NAME_TOO_LONG ((NTSTATUS)0xC0000106)
#define STATUS_KEY_DELETED ((NTSTATUS)0xC000017C)
#define REG_SZ 1
#define REG_DWORD 4

typedef unsigned char BOOLEAN, UCHAR, *PUCHAR;
typedef char CHAR;
typedef unsigned short WCHAR, USHORT, *PWCHAR, *PWSTR;
typedef const unsigned short *PCWSTR;
typedef unsigned int ULONG, *PULONG, ACCESS_MASK;
typedef size_t SIZE_T;
typedef int NTSTATUS;
typedef void *PVOID, *HANDLE, **PHANDLE, *PDEVICE_OBJECT;
typedef struct { USHORT Length, MaximumLength; PWCHAR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef enum { KeyBasicInformation } KEYINFO;
typedef enum { KeyValueBasicInformation, KeyValueFullInformation, KeyValuePartialInformation } VALUEINFO;
typedef struct { ULONG TitleIndex, Type, DataLength; UCHAR Data[1]; } KEY_VALUE_PARTIAL_INFORMATION;
#define FIELD_OFFSET(type, field) ((ULONG)offsetof(type, field))
/* ntddk.h's layouts; the time stamp as two words. */
typedef struct { ULONG LastWrite[2], TitleIndex, NameLength; WCHAR Name[1]; } KEY_BASIC_INFORMATION;
typedef struct { ULONG TitleIndex, Type, DataOffset, DataLength, NameLength; WCHAR Name[1]; } KEY_VALUE_FULL_INFORMATION;
typedef struct { WCHAR Service[64]; } WH_DRIVER;
typedef struct {
    PDEVICE_OBJECT Pdo;
    WH_DRIVER *Function, *AddRegDriver;
    ULONG Number;
    WCHAR AddRegId[96], DeviceId[128], KeyPath[160];
} WH_NODE;

#include HPURE
#include H600PURE
#include HTREE

static int checks, failures;
static void check(int ok, const char *name, int line)
{
    ++checks;
    if (ok) return;
    ++failures;
    printf("FAIL %s (line %d)\n", name, line);
}
#define CHECK(ok, name) check((ok) != 0, name, __LINE__)

/* -------------------------------------------------------- the registry */
typedef struct VALUE { WCHAR Name[64]; ULONG Type, Bytes; UCHAR Data[4096]; struct VALUE *Next; } VALUE;
typedef struct KEY { WCHAR Name[128]; struct KEY *Parent, *Child, *Next; VALUE *Value; } KEY;

static KEY root, devices[2][2];             /* the host's key; two nodes' driver and hardware keys */
static KEY serialComm;                      /* HARDWARE\DEVICEMAP\SERIALCOMM */
static BOOLEAN links[256], noWrite;         /* \DosDevices\COMn; a failing write of PortName */
static int handles, blocks;
static struct { PCWSTR Name; NTSTATUS Status; } failOpen, failMarker, failTarget;
static NTSTATUS present = STATUS_BUFFER_OVERFLOW;   /* a value that does not fit the probe's buffer */
static void (*afterMissing)(void);          /* run once a target was found without a value */
static int opened;
static BOOLEAN noLarge;                     /* no memory for more than the first buffer */
static int skipLines, nameLines;
static int logLines, failLines;
static ULONG lastKept, lastNode;
static UNICODE_STRING WhHostRegistryPath;

static SIZE_T WhWcsLen(PCWSTR s) { SIZE_T n = 0; while (s[n]) ++n; return n; }
static void WhWcsCopy(PWCHAR out, PCWSTR in, SIZE_T capacity)
{
    SIZE_T n = 0;
    while (in[n] && n + 1 < capacity) { out[n] = in[n]; ++n; }
    out[n] = 0;
}
static void WhWcsAppend(PWCHAR out, PCWSTR in, SIZE_T capacity)
{ SIZE_T n = WhWcsLen(out); WhWcsCopy(out + n, in, capacity - n); }
static void WhCopy(void *out, const void *in, size_t bytes) { memcpy(out, in, bytes); }
static void *WhAlloc(int pool, size_t bytes) { (void)pool; if (noLarge && bytes > 2048) return NULL; ++blocks; return malloc(bytes); }
static void WhFree(void *p) { --blocks; free(p); }
static WCHAR RtlUpcaseUnicodeChar(WCHAR c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int sameChars(PCWSTR a, SIZE_T n, PCWSTR b)
{
    SIZE_T i;
    for (i = 0; i < n; ++i) if (!b[i] || RtlUpcaseUnicodeChar(a[i]) != RtlUpcaseUnicodeChar(b[i])) return 0;
    return !b[n];
}
static int same(PCWSTR a, PCWSTR b) { return sameChars(a, WhWcsLen(a), b); }

static KEY *child(KEY *key, PCWSTR name, int create)
{
    KEY **at;
    for (at = &key->Child; *at; at = &(*at)->Next) if (same((*at)->Name, name)) return *at;
    if (!create) return NULL;
    *at = calloc(1, sizeof(**at));
    WhWcsCopy((*at)->Name, name, 128);
    (*at)->Parent = key;
    return *at;
}

static int underMarkers(KEY *key)
{
    for (; key; key = key->Parent) {
        SIZE_T n = WhWcsLen(key->Name);
        if (n > 10 && same(key->Name + n - 10, L".NoClobber")) return 1;
    }
    return 0;
}

static NTSTATUS WhOpenKey(PHANDLE out, HANDLE parent, PCWSTR name, BOOLEAN create)
{
    KEY *key;
    *out = (HANDLE)&opened;                 /* nothing a caller may use */
    if (!parent) key = name ? &serialComm : &root;
    else {
        if (failOpen.Name && same(name, failOpen.Name) && underMarkers(child(parent, name, 0))) return failOpen.Status;
        key = child(parent, name, create);
    }
    if (!key) return STATUS_OBJECT_NAME_NOT_FOUND;
    ++handles;
    *out = key;
    return STATUS_SUCCESS;
}
static void ZwClose(HANDLE key) { CHECK(key != (HANDLE)&opened, "only opened keys are closed"); --handles; }

static VALUE *value(KEY *key, PCWSTR name, SIZE_T chars)
{
    VALUE *v;
    for (v = key->Value; v; v = v->Next) if (sameChars(name, chars, v->Name)) return v;
    return NULL;
}

static NTSTATUS ZwEnumerateValueKey(HANDLE handle, ULONG index, VALUEINFO kind, PVOID buffer, ULONG bytes, PULONG got)
{
    VALUE *v = ((KEY *)handle)->Value;
    KEY_VALUE_FULL_INFORMATION *info = buffer;
    ULONG name;
    CHECK(kind == KeyValueFullInformation, "the values are read whole");
    while (v && index--) v = v->Next;
    if (!v) return STATUS_NO_MORE_ENTRIES;
    name = (ULONG)(WhWcsLen(v->Name) * sizeof(WCHAR));
    *got = (ULONG)sizeof(*info) + name + v->Bytes;
    if (*got > bytes) return STATUS_BUFFER_OVERFLOW;
    info->Type = v->Type;
    info->NameLength = name;
    info->DataOffset = (ULONG)sizeof(*info) + name;
    info->DataLength = v->Bytes;
    memcpy(info->Name, v->Name, name);
    memcpy((PUCHAR)buffer + info->DataOffset, v->Data, v->Bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS ZwEnumerateKey(HANDLE handle, ULONG index, KEYINFO kind, PVOID buffer, SIZE_T bytes, PULONG got)
{
    KEY *c = ((KEY *)handle)->Child;
    KEY_BASIC_INFORMATION *info = buffer;
    (void)kind;
    while (c && index--) c = c->Next;
    if (!c) return STATUS_NO_MORE_ENTRIES;
    info->NameLength = (ULONG)(WhWcsLen(c->Name) * sizeof(WCHAR));
    *got = (ULONG)sizeof(*info) + info->NameLength;
    if (*got > bytes) return STATUS_BUFFER_OVERFLOW;
    memcpy(info->Name, c->Name, info->NameLength);
    return STATUS_SUCCESS;
}

static void put(KEY *key, PCWSTR name, SIZE_T chars, ULONG type, const void *data, ULONG bytes)
{
    VALUE *v = value(key, name, chars), **at;
    if (!v) {
        v = calloc(1, sizeof(*v));
        memcpy(v->Name, name, chars * sizeof(WCHAR));
        for (at = &key->Value; *at; at = &(*at)->Next) ;
        *at = v;
    }
    v->Type = type;
    v->Bytes = bytes;
    memcpy(v->Data, data, bytes);
}

static NTSTATUS WhSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG zero, ULONG type, PVOID data, ULONG bytes)
{
    (void)zero;
    put(key, name->Buffer, name->Length / sizeof(WCHAR), type, data, bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS ZwQueryValueKey(HANDLE handle, PUNICODE_STRING name, VALUEINFO kind, PVOID buffer, ULONG bytes, PULONG got)
{
    KEY *key = handle;
    int marker = underMarkers(key);
    if (kind == KeyValuePartialInformation) {
        VALUE *v = value(key, name->Buffer, name->Length / sizeof(WCHAR));
        KEY_VALUE_PARTIAL_INFORMATION *info = buffer;
        if (!v) return STATUS_OBJECT_NAME_NOT_FOUND;
        *got = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + v->Bytes;
        if (*got > bytes) return STATUS_BUFFER_OVERFLOW;
        memset(buffer, 0xcc, bytes);
        info->Type = v->Type;
        info->DataLength = v->Bytes;
        memcpy(info->Data, v->Data, v->Bytes);
        return STATUS_SUCCESS;
    }
    CHECK(kind == KeyValueBasicInformation && bytes == 16 && !((size_t)buffer & 3), "the probe's buffer");
    if (marker && failMarker.Name && sameChars(name->Buffer, name->Length / sizeof(WCHAR), failMarker.Name))
        return failMarker.Status;
    if (!marker && failTarget.Name && sameChars(name->Buffer, name->Length / sizeof(WCHAR), failTarget.Name))
        return failTarget.Status;
    if (value(key, name->Buffer, name->Length / sizeof(WCHAR))) {
        *got = 12 + name->Length;
        return name->Length > 4 ? present : STATUS_SUCCESS;
    }
    if (!marker && afterMissing) {
        void (*run)(void) = afterMissing;
        afterMissing = NULL;
        run();
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

static void RtlInitUnicodeString(PUNICODE_STRING out, PCWSTR text)
{
    out->Buffer = (PWCHAR)text;
    out->Length = (USHORT)(WhWcsLen(text) * sizeof(WCHAR));
    out->MaximumLength = (USHORT)(out->Length + sizeof(WCHAR));
}
static void WhZero(void *p, size_t bytes) { memset(p, 0, bytes); }

static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes)
{
    VALUE *v = value(key, name, WhWcsLen(name));
    if (!v) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (v->Bytes > *bytes) return STATUS_BUFFER_OVERFLOW;
    memcpy(data, v->Data, v->Bytes);
    *bytes = v->Bytes;
    *type = v->Type;
    return STATUS_SUCCESS;
}

static NTSTATUS WhSetValue(HANDLE key, PCWSTR name, ULONG type, const void *data, ULONG bytes)
{
    if (noWrite) return STATUS_ACCESS_DENIED;
    put(key, name, WhWcsLen(name), type, data, bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS ZwDeleteValueKey(HANDLE key, PUNICODE_STRING name)
{
    VALUE **at;
    for (at = &((KEY *)key)->Value; *at; at = &(*at)->Next)
        if (sameChars(name->Buffer, name->Length / sizeof(WCHAR), (*at)->Name)) {
            VALUE *v = *at;
            *at = v->Next;
            free(v);
            return STATUS_SUCCESS;
        }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

static unsigned linkOf(PUNICODE_STRING name)
{
    unsigned number = 0, i;
    CHECK(!memcmp(name->Buffer, L"\\DosDevices\\COM", 15 * sizeof(WCHAR)), "a port's link");
    for (i = 15; name->Buffer[i]; ++i) number = number * 10 + name->Buffer[i] - '0';
    return number;
}
static int linksMade;
static NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING name, PUNICODE_STRING target)
{
    unsigned n = linkOf(name);
    (void)target;
    if (links[n]) return STATUS_OBJECT_NAME_COLLISION;
    links[n] = TRUE;
    ++linksMade;
    return STATUS_SUCCESS;
}
static NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING name)
{
    links[linkOf(name)] = FALSE;
    --linksMade;
    return STATUS_SUCCESS;
}

static NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key)
{
    CHECK(access == KEY_ALL_ACCESS, "the node's key is opened to write");
    ++handles;
    *key = &devices[*(int *)device][hardware];
    return STATUS_SUCCESS;
}

static void WhLog(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    if (strstr(format, "port")) { va_end(args); return; }
    if (strstr(format, "SymbolicName")) { ++nameLines; va_end(args); return; }
    if (strstr(format, "were not copied")) { ++skipLines; va_end(args); return; }
    ++logLines;
    if (strstr(format, "failed")) {
        ++failLines;
        lastNode = va_arg(args, ULONG);
    } else {
        (void)va_arg(args, PCWSTR);
        (void)va_arg(args, PCWSTR);
        lastNode = va_arg(args, ULONG);
        lastKept = va_arg(args, ULONG);
    }
    va_end(args);
}

#include "hpnp_addreg_under_test.h"

/* ------------------------------------------------------------ the cases */
static WH_DRIVER driver = { L"Demo" }, filter = { L"Filter" };
static int numbers[2] = { 0, 1 };
static WH_NODE nodes[2];
#define ID L"PCI\\VEN_1&DEV_1"

static KEY *at(PCWSTR service, PCWSTR part)
{
    KEY *key = child(child(child(child(&root, L"Drivers", 1), service, 1), L"AddReg", 1), L"PCI#VEN_1&DEV_1", 1);
    return child(key, part, 1);
}

static void text(KEY *key, PCWSTR name, const char *data) { put(key, name, WhWcsLen(name), REG_SZ, data, (ULONG)strlen(data) + 1); }
static void mark(KEY *key, PCWSTR name) { static const ULONG one = 1; put(key, name, WhWcsLen(name), REG_DWORD, &one, 4); }
static int is(KEY *key, PCWSTR name, const char *data)
{
    VALUE *v = key ? value(key, name, WhWcsLen(name)) : NULL;
    return v && !strcmp((char *)v->Data, data);
}

static void clear(KEY *key)
{
    while (key->Child) { KEY *c = key->Child; key->Child = c->Next; clear(c); free(c); }
    while (key->Value) { VALUE *v = key->Value; key->Value = v->Next; free(v); }
}

static void fresh(void)
{
    int i, j;
    clear(&root);
    clear(&serialComm);
    memset(links, 0, sizeof(links));
    noWrite = FALSE;
    skipLines = 0;
    for (i = 0; i < 2; ++i)
        for (j = 0; j < 2; ++j) clear(&devices[i][j]);
    memset(nodes, 0, sizeof(nodes));
    for (i = 0; i < 2; ++i) {
        nodes[i].Pdo = &numbers[i];
        nodes[i].Function = &driver;
        nodes[i].Number = 7 + (ULONG)i;
    }
    failOpen.Name = failMarker.Name = failTarget.Name = NULL;
    present = STATUS_BUFFER_OVERFLOW;
    afterMissing = NULL;
    logLines = failLines = 0;
}

static void apply(WH_DRIVER *from, int node)
{
    WhApplyAddReg(from, &nodes[node], ID);
    CHECK(!handles && !blocks, "keys and memory released");
}

/* Driver: Mode and "" marked, Plain not; Sub\Deep: Low marked; Hardware:
 * Tuning marked. */
static void template(void)
{
    KEY *part = at(L"Demo", L"Driver"), *markers = at(L"Demo", L"Driver.NoClobber");
    text(part, L"Mode", "inf");
    text(part, L"Plain", "inf");
    text(part, L"", "inf");
    text(child(child(part, L"Sub", 1), L"Deep", 1), L"Low", "inf");
    text(child(child(part, L"Sub", 1), L"Deep", 1), L"High", "inf");
    mark(markers, L"mode");
    mark(markers, L"");
    mark(child(child(markers, L"Sub", 1), L"Deep", 1), L"Low");
    text(at(L"Demo", L"Hardware"), L"Tuning", "inf");
    mark(at(L"Demo", L"Hardware.NoClobber"), L"Tuning");
}

static void users(int node)
{
    KEY *key = &devices[node][0];
    text(key, L"Mode", "user");
    text(key, L"Plain", "user");
    text(key, L"", "user");
    text(child(child(key, L"Sub", 1), L"Deep", 1), L"Low", "user");
    text(child(child(key, L"Sub", 1), L"Deep", 1), L"High", "user");
    text(&devices[node][1], L"Tuning", "user");
}

static KEY *deep(int node) { return child(child(&devices[node][0], L"Sub", 1), L"Deep", 1); }

static void writeUser(void) { text(&devices[0][0], L"Mode", "user"); }

static void rules(void)
{
    static const NTSTATUS presents[] = { STATUS_BUFFER_OVERFLOW, STATUS_BUFFER_TOO_SMALL, STATUS_SUCCESS };
    static const NTSTATUS bad[] = { STATUS_ACCESS_DENIED, STATUS_KEY_DELETED };
    KEY *driverKey = &devices[0][0];
    unsigned i;

    /* An older kit's template: no marker key. */
    fresh();
    text(at(L"Demo", L"Driver"), L"Mode", "inf");
    text(driverKey, L"Mode", "user");
    apply(&driver, 0);
    CHECK(is(driverKey, L"Mode", "inf") && lastKept == 0 && logLines == 1 && !failLines, "unmarked template overwrites");
    CHECK(same(nodes[0].AddRegId, ID) && nodes[0].AddRegDriver == &driver, "the settings' source is noted");

    for (i = 0; i < 3; ++i) {
        fresh();
        template();
        users(0);
        present = presents[i];
        apply(&driver, 0);
        CHECK(is(driverKey, L"Mode", "user") && is(&devices[0][1], L"Tuning", "user"), "marked present value kept");
        CHECK(is(driverKey, L"", "user"), "marked default value kept");
        CHECK(is(deep(0), L"Low", "user"), "marked subkey value kept");
        CHECK(is(driverKey, L"Plain", "inf") && is(deep(0), L"High", "inf"), "unmarked value overwritten");
        CHECK(lastKept == 4 && lastNode == 7 && logLines == 1, "the kept values are counted");
    }
    /* A value larger than the first buffer, and the one after it. */
    {
        static UCHAR large[4096];
        VALUE *v;
        for (i = 0; i < sizeof(large); ++i) large[i] = (UCHAR)(i * 7);
        fresh();
        put(at(L"Demo", L"Hardware"), L"Table", 5, 3, large, sizeof(large));
        text(at(L"Demo", L"Hardware"), L"Tuning", "inf");
        text(child(at(L"Demo", L"Hardware"), L"Sub", 1), L"Low", "inf");
        apply(&driver, 0);
        v = value(&devices[0][1], L"Table", 5);
        CHECK(v && v->Bytes == sizeof(large) && !memcmp(v->Data, large, sizeof(large)), "a large value is copied");
        CHECK(is(&devices[0][1], L"Tuning", "inf") && is(child(&devices[0][1], L"Sub", 1), L"Low", "inf"), "what follows a large value is copied");
    }
    /* What an earlier HOSTCTL cut, and the user's own values beside it. */
    {
        static const UCHAR table[] = { 0x11, 0, 0x3f, 0x3f, 0x10, 0x27 };
        static const WCHAR list[] = L"one\0two\0three\0", cutList[] = L"one\0two\0";
        static const struct { ULONG type; const void *data; ULONG bytes; int replaced; } old[] = {
            { 3, table, 2, 1 }, { 3, "\x11\x01", 2, 0 }, { 3, table, 3, 0 }, { 3, table, 1, 0 }, { 3, table, 0, 0 }, { REG_SZ, table, 2, 0 },
            { 7, cutList, sizeof(cutList), 1 }, { 7, L"one\0", 10, 0 }, { 7, L"one\0six\0", 18, 0 }, { 7, list, 16, 0 }, { REG_SZ, cutList, 18, 0 }
        };
        KEY *to = &devices[0][1];
        VALUE *v;
        for (i = 0; i < sizeof(old) / sizeof(old[0]); ++i) {
            const void *whole = old[i].type == 7 || i == 10 ? (const void *)list : table;
            ULONG type = whole == list ? 7 : 3, bytes = whole == list ? sizeof(list) : sizeof(table);
            fresh();
            put(at(L"Demo", L"Hardware"), L"Table", 5, type, whole, bytes);
            mark(at(L"Demo", L"Hardware.NoClobber"), L"Table");
            put(to, L"Table", 5, old[i].type, old[i].data, old[i].bytes);
            apply(&driver, 0);
            v = value(to, L"Table", 5);
            CHECK(!old[i].replaced || (v->Type == type && v->Bytes == bytes && !memcmp(v->Data, whole, bytes) && !lastKept), "a cut value is made whole");
            CHECK(old[i].replaced || (v->Type == old[i].type && v->Bytes == old[i].bytes && lastKept == 1), "a user's value beside a cut one is kept");
        }
        /* The marker, or its key, cannot be read. */
        for (i = 0; i < 2; ++i) {
            fresh();
            put(at(L"Demo", L"Hardware"), L"Table", 5, 3, table, sizeof(table));
            mark(at(L"Demo", L"Hardware.NoClobber"), L"Table");
            put(to, L"Table", 5, 3, table, 2);
            if (i) { failOpen.Name = L"Hardware.NoClobber"; failOpen.Status = STATUS_ACCESS_DENIED; }
            else { failMarker.Name = L"Table"; failMarker.Status = STATUS_ACCESS_DENIED; }
            apply(&driver, 0);
            CHECK(value(to, L"Table", 5)->Bytes == 2, "a cut value stays where its marker cannot be read");
        }
        /* A template of two items was never cut. */
        fresh();
        put(at(L"Demo", L"Hardware"), L"Table", 5, 3, table, 2);
        put(at(L"Demo", L"Hardware"), L"List", 4, 7, cutList, sizeof(cutList));
        mark(at(L"Demo", L"Hardware.NoClobber"), L"Table");
        mark(at(L"Demo", L"Hardware.NoClobber"), L"List");
        put(to, L"Table", 5, 3, table, 2);
        put(to, L"List", 4, 7, cutList, sizeof(cutList));
        apply(&driver, 0);
        CHECK(lastKept == 2, "a user's value beside a cut one is kept");
    }
    /* No memory for a large value: it alone is left out, and told of. */
    {
        static UCHAR large[4096];
        fresh();
        put(at(L"Demo", L"Hardware"), L"Table", 5, 3, large, sizeof(large));
        text(at(L"Demo", L"Hardware"), L"Tuning", "inf");
        noLarge = TRUE;
        apply(&driver, 0);
        noLarge = FALSE;
        CHECK(!value(&devices[0][1], L"Table", 5) && is(&devices[0][1], L"Tuning", "inf"), "what follows a value without memory is copied");
        CHECK(skipLines == 1, "a value left out is told of");
    }
    /* Another type is still a value of the name. */
    fresh();
    template();
    mark(driverKey, L"Mode");
    apply(&driver, 0);
    CHECK(value(driverKey, L"Mode", 4)->Type == REG_DWORD, "marked present value kept");

    fresh();
    template();
    apply(&driver, 0);
    CHECK(is(driverKey, L"Mode", "inf") && is(driverKey, L"", "inf") && is(deep(0), L"Low", "inf") &&
          is(&devices[0][1], L"Tuning", "inf") && lastKept == 0, "marked missing value seeded");

    /* Two controllers of one hardware ID. */
    fresh();
    template();
    text(driverKey, L"Mode", "first");
    text(&devices[1][0], L"Mode", "second");
    apply(&driver, 0);
    apply(&driver, 1);
    CHECK(is(driverKey, L"Mode", "first") && is(&devices[1][0], L"Mode", "second") && lastNode == 8,
          "each node keeps its own value");

    for (i = 0; i < 2; ++i) {
        /* The target cannot be read. */
        fresh();
        template();
        users(0);
        failTarget.Name = L"Mode";
        failTarget.Status = bad[i];
        apply(&driver, 0);
        CHECK(is(driverKey, L"Mode", "user") && failLines == 1 && logLines == 2, "reading failure keeps value");
        /* The marker cannot be read: kept when there, seeded when not. */
        fresh();
        template();
        users(0);
        failMarker.Name = L"Plain";
        failMarker.Status = bad[i];
        apply(&driver, 0);
        CHECK(is(driverKey, L"Plain", "user") && failLines == 1, "deleted marker handle keeps value");
        clear(driverKey);
        apply(&driver, 0);
        CHECK(is(driverKey, L"Plain", "inf"), "marker access error copies only missing");
        /* The marker key, then a marker subkey, cannot be opened. */
        fresh();
        template();
        users(0);
        value(driverKey, L"Plain", 5)->Name[0] = 'Q';
        failOpen.Name = L"Driver.NoClobber";
        failOpen.Status = bad[i];
        apply(&driver, 0);
        CHECK(is(driverKey, L"Mode", "user") && is(deep(0), L"High", "user") && is(driverKey, L"Plain", "inf") &&
              failLines == 1, "marker access error copies only missing");
        fresh();
        template();
        users(0);
        failOpen.Name = L"Sub";
        failOpen.Status = bad[i];
        apply(&driver, 0);
        CHECK(is(deep(0), L"Low", "user") && is(deep(0), L"High", "user") && is(driverKey, L"Plain", "inf") &&
              failLines == 1, "marker subkey error copies only missing");
    }

    /* A value written between the replay's two calls is lost once. */
    fresh();
    template();
    afterMissing = writeUser;
    apply(&driver, 0);
    CHECK(!afterMissing && is(driverKey, L"Mode", "inf"), "a value written between the two calls is lost");
    writeUser();
    apply(&driver, 0);
    CHECK(is(driverKey, L"Mode", "user"), "marked present value kept");

    /* The filters' templates come first, into the same key. */
    fresh();
    template();
    users(0);
    text(at(L"Filter", L"Driver"), L"Mode", "filter");
    apply(&filter, 0);
    apply(&driver, 0);
    CHECK(is(driverKey, L"Mode", "filter"), "a filter's plain value ends in the key");
}

static void interfaces(void)
{
    KEY entry;
    memset(&entry, 0, sizeof(entry));
    fresh();
    template();
    text(child(at(L"Demo", L"Interfaces"), L"Wave", 1), L"Mode", "inf");
    mark(child(at(L"Demo", L"Interfaces.NoClobber"), L"Wave", 1), L"Mode");
    WhWcsCopy(nodes[0].AddRegId, ID, 96);
    nodes[0].AddRegDriver = &driver;
    text(&entry, L"Mode", "user");
    CHECK(interfaceAddReg(&nodes[0], L"Wave", &entry, FALSE) == STATUS_SUCCESS && is(&entry, L"Mode", "inf"),
          "an interface's values are copied as before");
    text(&entry, L"Mode", "user");
    CHECK(interfaceAddReg(&nodes[0], L"Wave", &entry, TRUE) == STATUS_SUCCESS && is(&entry, L"Mode", "inf"),
          "an interface's values are copied as before");
    CHECK(!handles && !blocks, "keys and memory released");
    clear(&entry);
}

static void longPaths(void)
{
    WCHAR part[128], id[96];
    HANDLE key;
    KEY *ids, *made;
    ULONG i;
    fresh();
    for (i = 0; i < 95; ++i) id[i] = 'i';
    id[95] = 0;
    for (i = 0; i < 63; ++i) driver.Service[i] = 's';
    driver.Service[63] = 0;
    /* 8 + 63 + 8 + 95 + 1 leaves 84 characters for the part. */
    ids = child(child(child(child(&root, L"Drivers", 1), driver.Service, 1), L"AddReg", 1), id, 1);
    for (i = 0; i < 85; ++i) part[i] = 'p';
    part[84] = 0;
    child(ids, part, 1);
    CHECK(WhOpenAddReg(&driver, id, part, &key) == STATUS_SUCCESS && key == child(ids, part, 0), "longest path opens");
    ZwClose(key);
    part[84] = 'p';
    part[85] = 0;
    CHECK(WhOpenAddReg(&driver, id, part, &key) == STATUS_NAME_TOO_LONG && !handles, "long path refused");
    WhWcsCopy(driver.Service, L"Demo", 64);

    for (i = 0; i < 100; ++i) part[i] = 'c';
    part[99] = 0;
    made = child(&root, part, 1);
    child(made, L"c", 1);                   /* what the rest of a cut component would find */
    CHECK(openPath(&root, part, &key) == STATUS_SUCCESS && key == made, "longest component opens");
    ZwClose(key);
    part[99] = 'c';
    part[100] = 0;
    CHECK(openPath(&root, part, &key) == STATUS_NAME_TOO_LONG && !handles, "long component refused");
    handles = 0;
}

static void wide(KEY *key, PCWSTR name, PCWSTR data)
{ put(key, name, WhWcsLen(name), REG_SZ, data, (ULONG)(WhWcsLen(data) + 1) * sizeof(WCHAR)); }
static int port(int node, PCWSTR name)
{
    VALUE *v = value(&devices[node][1], L"PortName", 8);
    return name ? v && v->Type == REG_SZ && v->Bytes == (WhWcsLen(name) + 1) * sizeof(WCHAR) && same((PCWSTR)v->Data, name) : !v;
}
static void portTemplate(PCWSTR name)
{
    fresh();
    wide(at(L"Demo", L"Hardware"), L"PortName", name);
    mark(at(L"Demo", L"Hardware.NoClobber"), L"PortName");
}
static KEY *away(PCWSTR device) { return child(child(child(&root, L"Devices", 1), device, 1), L"Device Parameters", 1); }

/* A port's name (record 0216). */
static void portNames(void)
{
    static const PCWSTR odd[] = { L"COM", L"COM0", L"COM03", L"COM3a", L"COM256", L"LPT3", L"COM1000" };
    unsigned i;

    portTemplate(L"COM*");
    apply(&driver, 0);
    CHECK(port(0, L"COM3") && !linksMade, "the first name after the board's ports");
    apply(&driver, 0);
    CHECK(port(0, L"COM3"), "a chosen name stays");
    links[3] = TRUE;
    apply(&driver, 0);
    CHECK(port(0, L"COM3"), "a chosen name stays");
    wide(away(L"first"), L"PortName", L"COM3");
    links[3] = FALSE;
    apply(&driver, 1);
    CHECK(port(1, L"COM4"), "two adapters get two names");

    portTemplate(L"COM*");
    wide(&serialComm, L"\\Device\\Serial2", L"com3");
    wide(child(&root, L"RdcUsbSerialPorts", 1), L"0403-6001", L"COM4");
    wide(away(L"absent"), L"PortName", L"COM5");
    child(child(&root, L"Devices", 1), L"no hardware key", 1);
    wide(away(L"another"), L"PortName", L"COM7");
    links[6] = TRUE;
    apply(&driver, 0);
    CHECK(port(0, L"COM8") && links[6] && !linksMade, "every kind of name in use is passed over");

    portTemplate(L"COM*");
    wide(&serialComm, L"longer than the buffer", L"");
    serialComm.Value->Bytes = 4096;
    wide(&serialComm, L"longer than any port's name", L"0123456789012345678901234567");
    wide(&serialComm, L"\\Device\\Serial2", L"COM3");
    for (i = 0; i < sizeof(odd) / sizeof(odd[0]); ++i) wide(away(odd[i]), L"PortName", odd[i]);
    apply(&driver, 0);
    CHECK(port(0, L"COM4"), "a value that is no port's name counts for nothing");

    portTemplate(L"COM*");
    for (i = 3; i < 12; ++i) links[i] = TRUE;
    apply(&driver, 0);
    CHECK(port(0, L"COM12"), "a number of two digits");
    for (i = 12; i < 123; ++i) links[i] = TRUE;
    apply(&driver, 1);
    CHECK(port(1, L"COM123"), "a number of three digits");

    portTemplate(L"COM9");
    apply(&driver, 0);
    CHECK(port(0, L"COM9"), "a name the INF gives is left");
    portTemplate(L"COM*");
    wide(&devices[0][1], L"PortName", L"COM9");
    apply(&driver, 0);
    CHECK(port(0, L"COM9"), "a name the user gave is left");
    /* An earlier host copied the text as it stands. */
    portTemplate(L"COM*");
    wide(&devices[0][1], L"PortName", L"COM*");
    apply(&driver, 0);
    CHECK(port(0, L"COM3"), "the text itself is no name");

    portTemplate(L"COM*");
    memset(links, TRUE, sizeof(links));
    apply(&driver, 0);
    CHECK(port(0, NULL) && !linksMade, "no name when none is free");
    links[200] = FALSE;
    apply(&driver, 0);
    CHECK(port(0, L"COM200"), "tried again at the next start");
    portTemplate(L"COM*");
    noWrite = TRUE;
    apply(&driver, 0);
    CHECK(port(0, NULL), "no name when it cannot be written");
}

/* A USB device's SymbolicName, which FTDI's bus driver reads its serial
 * number from; and the look for a key that makes none. */
static void symbolicName(PCWSTR id, PCWSTR key)
{
    WhWcsCopy(nodes[1].DeviceId, id, 128);
    WhWcsCopy(nodes[1].KeyPath, key, 160);
    WhSetUsbDeviceName(&nodes[1]);
    CHECK(!handles && !blocks, "keys and memory released");
}
static int symbolic(PCWSTR expected)
{
    VALUE *v = value(&devices[1][1], L"SymbolicName", 12);
    return expected ? v && v->Type == REG_SZ && v->Bytes == 2 * (WhWcsLen(expected) + 1) && !memcmp(v->Data, expected, v->Bytes) : !v;
}
#define USBDEV L"#{a5dcbf10-6530-11d2-901f-00c04fb951ed}"
static void deviceNames(void)
{
    WCHAR longest[160] = L"USB#VID_0403&PID_6001#";
    int i;
    fresh();
    symbolicName(L"USB\\RDCUEHCI_HUB&VID_0409&PID_55AA", L"USB#RDCUEHCI_HUB&VID_0409&PID_55AA#1");
    CHECK(symbolic(NULL), "a hub gets no name");
    symbolicName(L"USB\\VID_0403&PID_6010&MI_00", L"USB#VID_0403&PID_6010&MI_00#1234ABCD&00");
    symbolicName(L"USB\\VID_0403&PID_6010&REV_0500&MI_01", L"Usb.Serial.04036010.0123456789ABCDEF.01");
    CHECK(symbolic(NULL), "a function gets no name");
    symbolicName(L"PCI\\VEN_0403&DEV_6001", L"Pci.0.3.0");
    symbolicName(L"USB\\VID_0403&PID_60011", L"USB#VID_0403&PID_60011#A");
    symbolicName(L"USB\\VID_0403", L"USB#VID_0403#A");
    symbolicName(L"USB\\VID_0403&PID_6001", L"");
    CHECK(symbolic(NULL), "another ID gets no name");
    symbolicName(L"USB\\VID_0403&PID_6001", L"USB#VID_0403&PID_6001#FTA00001");
    CHECK(symbolic(L"\\??\\USB#Vid_0403&Pid_6001#FTA00001" USBDEV), "the serial number in the name");
    symbolicName(L"USB\\VID_0403&PID_6001", L"USB#VID_0403&PID_6001#AD375BD0&4");
    CHECK(symbolic(L"\\??\\USB#Vid_0403&Pid_6001#AD375BD0&4" USBDEV), "the socket in the name");
    symbolicName(L"USB\\VID_0403&PID_6001", L"USB#VID_0403&PID_6001#A#B");
    CHECK(value(&devices[1][1], L"SymbolicName", 12)->Bytes == 2 * (26 + 8 + 39 + 1), "no end inside the serial number");
    symbolicName(L"USB\\VID_0403&PID_6001&REV_0600", L"Usb.Serial.04036001.0123456789ABCDEF");
    CHECK(symbolic(L"\\??\\USB#Vid_0403&Pid_6001#0123456789ABCDEF" USBDEV), "a WINUSB device with a serial number");
    symbolicName(L"USB\\VID_0403&PID_6001&REV_0600", L"4097");
    CHECK(symbolic(L"\\??\\USB#Vid_0403&Pid_6001#4097" USBDEV), "a WINUSB device without one");
    for (i = 0; i < 32; ++i) longest[22 + i] = 'S';
    symbolicName(L"USB\\VID_0403&PID_6001", longest);
    CHECK(value(&devices[1][1], L"SymbolicName", 12)->Bytes == 2 * (26 + 32 + 39 + 1), "the longest number a reader takes");
    longest[22 + 32] = 'S';
    symbolicName(L"USB\\VID_0403&PID_6001", longest);
    CHECK(value(&devices[1][1], L"SymbolicName", 12)->Bytes == 2 * (26 + 8 + 39 + 1), "a longer one is shortened, not cut");
    noWrite = TRUE;
    nameLines = 0;
    symbolicName(L"USB\\VID_0403&PID_6001", L"USB#VID_0403&PID_6001#FTA00001");
    CHECK(nameLines == 1, "a failed write is told");

    fresh();
    CHECK(!WhDeviceKeyExists(L"A") && !child(&root, L"Devices", 0), "the look makes no key");
    child(child(&root, L"Devices", 1), L"A", 1);
    CHECK(WhDeviceKeyExists(L"A") && !WhDeviceKeyExists(L"B") && !child(child(&root, L"Devices", 0), L"B", 0), "the look makes no key");
    CHECK(!handles, "keys and memory released");
}

int main(void)
{
    rules();
    portNames();
    deviceNames();
    interfaces();
    longPaths();
    fresh();
    printf("%s: hpnp_addreg_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
