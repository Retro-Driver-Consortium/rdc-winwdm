/* Host test of the stage-2 registry and string module (src/kernel/vxd_reg.c,
 * design record 0004, section 3.8): an in-memory registry with ANSI names
 * and strings stands in for the VMM registry services, a small table for
 * the handle table, and malloc for the pool. Every service is reached
 * through the module's export table, as a hosted driver reaches it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "vxd_host.h"
#include "wdmregabi.h"
#include "wdmregroot.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ------------------------------------------------------------ pool */

static long outstanding;
static WK_HKEY flushedKey;
static ULONG platformKind = 1;
ULONG WkPlatKind(VOID) { return platformKind; }
ULONG WkPlatDisable(VOID) { return 0; }
VOID WkPlatRestore(ULONG token) { (void)token; }
VOID WvKeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state) { (void)type; event->SignalState = state; }
NTSTATUS WvKeWaitForSingleObject(PVOID object, KWAIT_REASON why, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{ (void)object; (void)why; (void)mode; (void)alertable; (void)timeout; abort(); }
LONG WkPlatRegFlushKey(WK_HKEY key) { flushedKey = key; return 0; }

PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID p = calloc(1, bytes ? bytes : 1);
    if (p) ++outstanding;
    return p;
}
VOID WkPoolFree(PVOID address) { if (address) { --outstanding; free(address); } }

/* ---------------------------------------------------------- handles */

static struct { int used; UCHAR kind; ULONG_PTR value; } handles[64];
HANDLE WkHandleCreate(UCHAR kind, ULONG_PTR value)
{
    int i;
    for (i = 0; i < 64; ++i)
        if (!handles[i].used) {
            handles[i].used = 1; handles[i].kind = kind; handles[i].value = value;
            return (HANDLE)(ULONG_PTR)((i + 1) * 4);
        }
    return NULL;
}
static int slotOf(HANDLE h)
{
    ULONG_PTR v = (ULONG_PTR)h;
    if (!v || v % 4 || v / 4 > 64 || !handles[v / 4 - 1].used) return -1;
    return (int)(v / 4 - 1);
}
BOOLEAN WkHandleLookup(HANDLE handle, UCHAR kind, ULONG_PTR *value)
{
    int i = slotOf(handle);
    if (i < 0 || handles[i].kind != kind) return FALSE;
    *value = handles[i].value;
    return TRUE;
}
BOOLEAN WkHandleRemove(HANDLE handle, UCHAR *kind, ULONG_PTR *value)
{
    int i = slotOf(handle);
    if (i < 0) return FALSE;
    *kind = handles[i].kind; *value = handles[i].value; handles[i].used = 0;
    return TRUE;
}

/* --------------------------------------------- the in-memory registry */

typedef struct Value { char name[64]; ULONG type; UCHAR data[512]; ULONG bytes; struct Value *next; } Value;
typedef struct Node { char name[64]; struct Node *child, *next; Value *values; } Node;
static Node machine, users, deletedNode;
static void freeTree(Node *n);
static Node *keys[256];
static int openKeys;

static Node *nodeOf(WK_HKEY k)
{
    if (k == WK_HKEY_LOCAL_MACHINE) return &machine;
    if (k == WK_HKEY_USERS) return &users;
    if (k >= 1 && k < 256) return keys[k];
    return NULL;
}
static int same(const char *a, const char *b)
{
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) ++a, ++b;
    return tolower((unsigned char)*a) == tolower((unsigned char)*b);
}
static Node *walk(Node *n, const char *path, int create)
{
    char part[64];
    while (n && *path) {
        size_t len = 0;
        Node *c;
        while (*path == '\\') ++path;
        if (!*path) break;
        while (path[len] && path[len] != '\\' && len < 63) part[len] = path[len], ++len;
        part[len] = 0;
        path += len;
        for (c = n->child; c && !same(c->name, part); c = c->next) ;
        if (!c && create) {
            c = calloc(1, sizeof(*c));
            strcpy(c->name, part);
            c->next = n->child; n->child = c;
        }
        n = c;
    }
    return n;
}
static LONG giveKey(Node *n, WK_HKEY *result)
{
    WK_HKEY k;
    for (k = 1; k < 256; ++k) if (!keys[k]) { keys[k] = n; *result = k; ++openKeys; return 0; }
    return 8;
}
LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    Node *n = walk(nodeOf(parent), subkey ? subkey : "", 0);
    return n ? giveKey(n, result) : WK_ERROR_FILE_NOT_FOUND;
}
LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    Node *n = walk(nodeOf(parent), subkey ? subkey : "", 1);
    return n ? giveKey(n, result) : WK_ERROR_FILE_NOT_FOUND;
}
LONG WkPlatRegCloseKey(WK_HKEY key)
{
    if (key < 1 || key >= 256 || !keys[key]) return 6;
    keys[key] = NULL; --openKeys;
    return 0;
}
static Value *findValue(Node *n, const char *name)
{
    Value *v;
    for (v = n->values; v; v = v->next) if (same(v->name, name ? name : "")) return v;
    return NULL;
}
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    Node *n = nodeOf(key);
    Value *v = n ? findValue(n, name) : NULL;
    if (!v) return WK_ERROR_FILE_NOT_FOUND;
    if (type) *type = v->type;
    if (data && *bytes < v->bytes) { *bytes = v->bytes; return WK_ERROR_MORE_DATA; }
    if (data) memcpy(data, v->data, v->bytes);
    *bytes = v->bytes;
    return 0;
}
LONG WkPlatRegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    Node *n = nodeOf(key);
    Value *v;
    if (!n || bytes > 512) return 87;
    v = findValue(n, name);
    if (!v) { v = calloc(1, sizeof(*v)); strcpy(v->name, name ? name : ""); v->next = n->values; n->values = v; }
    v->type = type; v->bytes = bytes; memcpy(v->data, data, bytes);
    return 0;
}
LONG WkPlatRegDeleteValue(WK_HKEY key, PCSTR name)
{
    Node *n = nodeOf(key);
    Value **p;
    if (!n) return 6;
    for (p = &n->values; *p; p = &(*p)->next)
        if (same((*p)->name, name ? name : "")) { Value *v = *p; *p = v->next; free(v); return 0; }
    return WK_ERROR_FILE_NOT_FOUND;
}
LONG WkPlatRegDeleteKey(WK_HKEY parent, PCSTR subkey)
{
    char path[512], *cut;
    Node *holder = nodeOf(parent), **p;
    strcpy(path, subkey);
    cut = strrchr(path, '\\');
    if (cut) { *cut = 0; holder = walk(holder, path, 0); }
    for (p = &holder->child; holder && *p; p = &(*p)->next)
        if (same((*p)->name, cut ? cut + 1 : path)) {
            Node *n = *p;
            WK_HKEY k;
            *p = n->next;
            freeTree(n);
            for (k = 1; k < 256; ++k) if (keys[k] == n) keys[k] = &deletedNode;
            free(n);
            return 0;
        }
    return WK_ERROR_FILE_NOT_FOUND;
}
LONG WkPlatRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars)
{
    Node *n = nodeOf(key), *c;
    if (!n) return 6;
    for (c = n->child; c && index; c = c->next) --index;
    if (!c) return WK_ERROR_NO_MORE_ITEMS;
    if (strlen(c->name) + 1 > chars) return WK_ERROR_MORE_DATA;
    strcpy(name, c->name);
    return 0;
}
LONG WkPlatRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars,
    PULONG type, PVOID data, PULONG bytes)
{
    Node *n = nodeOf(key);
    Value *v;
    if (!n) return 6;
    for (v = n->values; v && index; v = v->next) --index;
    if (!v) return WK_ERROR_NO_MORE_ITEMS;
    if (strlen(v->name) + 1 > *nameChars) return WK_ERROR_MORE_DATA;
    strcpy(name, v->name); *nameChars = (ULONG)strlen(v->name);
    if (type) *type = v->type;
    if (data) { if (*bytes < v->bytes) return WK_ERROR_MORE_DATA; memcpy(data, v->data, v->bytes); }
    if (bytes) *bytes = v->bytes;
    return 0;
}
static Node *at(Node *root, const char *path) { return walk(root, path, 0); }
static void freeTree(Node *n)
{
    Node *c = n->child;
    while (n->values) { Value *v = n->values; n->values = v->next; free(v); }
    while (c) { Node *next = c->next; freeTree(c); free(c); c = next; }
    n->child = NULL;
}

/* -------------------------------------------------- the services */

static void *service(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkRegistryExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: %s not exported\n", name);
    exit(1);
}
typedef NTSTATUS (*CREATEKEY)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, ULONG, PUNICODE_STRING, ULONG, PULONG);
typedef NTSTATUS (*OPENKEY)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
typedef NTSTATUS (*QUERYVALUE)(HANDLE, PUNICODE_STRING, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);
typedef NTSTATUS (*SETVALUE)(HANDLE, PUNICODE_STRING, ULONG, ULONG, PVOID, ULONG);
typedef NTSTATUS (*DELVALUE)(HANDLE, PUNICODE_STRING);
typedef NTSTATUS (*ENUMKEY)(HANDLE, ULONG, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG);
typedef NTSTATUS (*ENUMVALUE)(HANDLE, ULONG, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);
typedef NTSTATUS (*QUERYTABLE)(ULONG, PCWSTR, PRTL_QUERY_REGISTRY_TABLE, PVOID, PVOID);
typedef NTSTATUS (*WRITEVALUE)(ULONG, PCWSTR, PCWSTR, ULONG, PVOID, ULONG);
typedef NTSTATUS (*KEYCALL)(ULONG, PWSTR);

static UNICODE_STRING us(const WCHAR *s)
{
    UNICODE_STRING u;
    USHORT n = 0;
    while (s[n]) ++n;
    u.Buffer = (PWSTR)s; u.Length = n * 2; u.MaximumLength = n * 2 + 2;
    return u;
}
static int wideIs(const WCHAR *w, const char *a)
{
    while (*a) if (*w++ != (UCHAR)*a++) return 0;
    return *w == 0;
}
static void closeHandle(HANDLE h)
{
    UCHAR kind; ULONG_PTR value;
    if (WkHandleRemove(h, &kind, &value) && kind == WK_HANDLE_KEY) WkRegCloseKey(value);
}

static void testPaths(void)
{
    KEYCALL create = service("RtlCreateRegistryKey"), check = service("RtlCheckRegistryKey");
    CHECK(create(RTL_REGISTRY_SERVICES, (PWSTR)u"SvcA") == STATUS_SUCCESS);
    CHECK(at(&machine, "System\\CurrentControlSet\\Services\\SvcA") != NULL);
    CHECK(create(RTL_REGISTRY_CONTROL, (PWSTR)u"CtlA\\Deep") == STATUS_SUCCESS);
    CHECK(at(&machine, "System\\CurrentControlSet\\Control\\CtlA\\Deep") != NULL);
    CHECK(create(RTL_REGISTRY_WINDOWS_NT, (PWSTR)u"NtA") == STATUS_SUCCESS);
    CHECK(at(&machine, "Software\\Microsoft\\Windows NT\\CurrentVersion\\NtA") != NULL);
    CHECK(create(RTL_REGISTRY_DEVICEMAP, (PWSTR)u"\\MapA") == STATUS_SUCCESS);
    CHECK(at(&machine, "Hardware\\DeviceMap\\MapA") != NULL);
    CHECK(create(RTL_REGISTRY_USER, (PWSTR)u"UsrA") == STATUS_SUCCESS);
    CHECK(at(&users, ".Default\\UsrA") != NULL);
    CHECK(create(RTL_REGISTRY_ABSOLUTE, (PWSTR)u"\\REGISTRY\\MACHINE\\Software\\AbsA") == STATUS_SUCCESS);
    CHECK(at(&machine, "Software\\AbsA") != NULL);
    CHECK(create(RTL_REGISTRY_ABSOLUTE, (PWSTR)u"\\Registry\\User\\U2") == STATUS_SUCCESS);
    CHECK(at(&users, "U2") != NULL);
    CHECK(create(RTL_REGISTRY_ABSOLUTE, (PWSTR)u"\\Registry\\Machinery\\X") == STATUS_OBJECT_PATH_SYNTAX_BAD);
    /* NTKERN's Windows 9x form: no \Registry prefix, under HKEY_LOCAL_MACHINE. */
    CHECK(create(RTL_REGISTRY_ABSOLUTE, (PWSTR)u"System\\CurrentControlSet\\Services\\Class\\USB\\0000") == STATUS_SUCCESS);
    CHECK(at(&machine, "System\\CurrentControlSet\\Services\\Class\\USB\\0000") != NULL);
    CHECK(create(RTL_REGISTRY_ABSOLUTE, (PWSTR)u"\\Machine\\X") == STATUS_OBJECT_PATH_SYNTAX_BAD);
    CHECK(create(9, (PWSTR)u"X") == STATUS_INVALID_PARAMETER);
    CHECK(check(RTL_REGISTRY_SERVICES, (PWSTR)u"SvcA") == STATUS_SUCCESS);
    CHECK(check(RTL_REGISTRY_SERVICES, (PWSTR)u"Nobody") == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(check(RTL_REGISTRY_SERVICES, NULL) == STATUS_SUCCESS);
}

static void testZw(void)
{
    CREATEKEY zwCreate = service("ZwCreateKey");
    OPENKEY zwOpen = service("ZwOpenKey");
    QUERYVALUE zwQuery = service("ZwQueryValueKey");
    SETVALUE zwSet = service("ZwSetValueKey");
    DELVALUE zwDelete = service("ZwDeleteValueKey");
    ENUMKEY zwEnumKey = service("ZwEnumerateKey");
    ENUMVALUE zwEnumValue = service("ZwEnumerateValueKey");
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name = us(u"\\Registry\\Machine\\Software\\ZwTest"), rel = us(u"Child"), v;
    HANDLE key = NULL, child = NULL;
    ULONG disposition = 0, result = 0, dword = 0x12345678;
    UCHAR buffer[256];
    PKEY_VALUE_PARTIAL_INFORMATION partial = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    PKEY_VALUE_FULL_INFORMATION full = (PKEY_VALUE_FULL_INFORMATION)buffer;
    PKEY_VALUE_BASIC_INFORMATION basic = (PKEY_VALUE_BASIC_INFORMATION)buffer;
    PKEY_BASIC_INFORMATION keyInfo = (PKEY_BASIC_INFORMATION)buffer;
    static const WCHAR text[] = { 'c', 'a', 'f', 0xe9, 0x263a, 0 };
    static const WCHAR asciiText[] = { 'c', 'a', 'f', 'e', '!', 0 };
    static const WCHAR multi[] = { 'a', 0, 'b', 'c', 0, 0 };
    UCHAR blob[6] = { 1, 2, 3, 0x80, 0xff, 0 };
    Value *raw;
    ULONG i, count;

    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    CHECK(zwOpen(&key, KEY_READ, &oa) == STATUS_OBJECT_NAME_NOT_FOUND && key == NULL);
    CHECK(zwCreate(&key, KEY_ALL_ACCESS, &oa, 0, NULL, 0, &disposition) == STATUS_SUCCESS);
    CHECK(disposition == REG_CREATED_NEW_KEY);
    closeHandle(key);
    CHECK(zwCreate(&key, KEY_ALL_ACCESS, &oa, 0, NULL, 0, &disposition) == STATUS_SUCCESS);
    CHECK(disposition == REG_OPENED_EXISTING_KEY);
    InitializeObjectAttributes(&oa, &rel, 0, key, NULL);
    CHECK(zwCreate(&child, KEY_ALL_ACCESS, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    CHECK(at(&machine, "Software\\ZwTest\\Child") != NULL);

    v = us(u"Dword");
    CHECK(zwSet(key, &v, 0, REG_DWORD, &dword, 4) == STATUS_SUCCESS);
    v = us(u"Text");
    /* ASCII only (vxd_reg.c, WK_ASCII): a string with a character above 7Fh is refused. */
    CHECK(zwSet(key, &v, 0, REG_SZ, (PVOID)text, sizeof(text)) == STATUS_UNMAPPABLE_CHARACTER);
    CHECK(findValue(at(&machine, "Software\\ZwTest"), "Text") == NULL);
    CHECK(zwSet(key, &v, 0, REG_SZ, (PVOID)asciiText, sizeof(asciiText)) == STATUS_SUCCESS);
    raw = findValue(at(&machine, "Software\\ZwTest"), "Text");
    CHECK(raw && raw->bytes == 6 && !memcmp(raw->data, "caf\x65!", 6));
    v = us(u"Multi");
    CHECK(zwSet(key, &v, 0, REG_MULTI_SZ, (PVOID)multi, sizeof(multi)) == STATUS_SUCCESS);
    raw = findValue(at(&machine, "Software\\ZwTest"), "Multi");
    CHECK(raw && raw->bytes == 6 && !memcmp(raw->data, "a\0bc\0\0", 6));
    v = us(u"Blob");
    CHECK(zwSet(key, &v, 0, REG_BINARY, blob, 6) == STATUS_SUCCESS);
    raw = findValue(at(&machine, "Software\\ZwTest"), "Blob");
    CHECK(raw && raw->bytes == 6 && !memcmp(raw->data, blob, 6));
    CHECK(zwSet((HANDLE)(ULONG_PTR)400, &v, 0, REG_BINARY, blob, 6) == STATUS_INVALID_HANDLE);

    v = us(u"Dword");
    CHECK(zwQuery(key, &v, KeyValuePartialInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS);
    CHECK(partial->Type == REG_DWORD && partial->DataLength == 4 && *(ULONG *)partial->Data == dword);
    CHECK(result == FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 4);
    v = us(u"Text");
    CHECK(zwQuery(key, &v, KeyValuePartialInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS);
    CHECK(partial->Type == REG_SZ && partial->DataLength == 12);
    CHECK(((WCHAR *)partial->Data)[3] == 'e' && ((WCHAR *)partial->Data)[4] == '!' && ((WCHAR *)partial->Data)[5] == 0);
    CHECK(zwQuery(key, &v, KeyValuePartialInformation, buffer, 4, &result) == STATUS_BUFFER_TOO_SMALL);
    CHECK(result == FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 12);
    memset(buffer, 0, sizeof(buffer));
    CHECK(zwQuery(key, &v, KeyValuePartialInformation, buffer, FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 2, &result) == STATUS_BUFFER_OVERFLOW);
    CHECK(partial->Type == REG_SZ && partial->DataLength == 12);
    CHECK(zwQuery(key, &v, KeyValueFullInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS);
    CHECK(full->Type == REG_SZ && full->NameLength == 8 && full->DataLength == 12 && full->DataOffset % 4 == 0);
    CHECK(full->Name[0] == 'T' && full->Name[3] == 't');
    CHECK(((WCHAR *)(buffer + full->DataOffset))[0] == 'c' && result == full->DataOffset + 12);
    CHECK(zwQuery(key, &v, KeyValueBasicInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS);
    CHECK(basic->Type == REG_SZ && basic->NameLength == 8 && basic->Name[0] == 'T');
    CHECK(zwQuery(key, &v, KeyValueBasicInformation, buffer, 3, &result) == STATUS_BUFFER_TOO_SMALL);
    v = us(u"Multi");
    CHECK(zwQuery(key, &v, KeyValuePartialInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS);
    CHECK(partial->Type == REG_MULTI_SZ && partial->DataLength == 12 && ((WCHAR *)partial->Data)[2] == 'b');
    v = us(u"Blob");
    CHECK(zwQuery(key, &v, KeyValuePartialInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS);
    CHECK(partial->Type == REG_BINARY && partial->DataLength == 6 && !memcmp(partial->Data, blob, 6));
    /* A string the registry holds without a terminator reads with one. */
    for (i = 1; i < 256 && keys[i] != at(&machine, "Software\\ZwTest"); ++i) ;
    WkPlatRegSetValue(i, "Bare", REG_SZ, "xy", 2);
    v = us(u"Bare");
    CHECK(zwQuery(key, &v, KeyValuePartialInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS);
    CHECK(partial->DataLength == 6 && ((WCHAR *)partial->Data)[2] == 0);
    v = us(u"Missing");
    CHECK(zwQuery(key, &v, KeyValuePartialInformation, buffer, sizeof(buffer), &result) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(zwQuery(key, &v, (KEY_VALUE_INFORMATION_CLASS)9, buffer, sizeof(buffer), &result) != STATUS_SUCCESS);

    for (count = 0; zwEnumValue(key, count, KeyValueBasicInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS; ++count) ;
    CHECK(count == 5);
    CHECK(zwEnumValue(key, count, KeyValueBasicInformation, buffer, sizeof(buffer), &result) == STATUS_NO_MORE_ENTRIES);
    CHECK(zwEnumKey(key, 0, KeyBasicInformation, buffer, sizeof(buffer), &result) == STATUS_SUCCESS);
    CHECK(keyInfo->NameLength == 10 && keyInfo->Name[0] == 'C' && keyInfo->Name[4] == 'd');
    CHECK(zwEnumKey(key, 1, KeyBasicInformation, buffer, sizeof(buffer), &result) == STATUS_NO_MORE_ENTRIES);
    CHECK(zwEnumKey(key, 0, KeyBasicInformation, buffer, 2, &result) == STATUS_BUFFER_TOO_SMALL);

    v = us(u"Bare");
    CHECK(zwDelete(key, &v) == STATUS_SUCCESS);
    CHECK(zwDelete(key, &v) == STATUS_OBJECT_NAME_NOT_FOUND);
    closeHandle(child);
    closeHandle(key);
}

/* Query routine recorder. */
static int calls;
static ULONG lastType, lastLength;
static WCHAR lastData[64];
static int lastNameNull;
static NTSTATUS NTAPI record(PWSTR name, ULONG type, PVOID data, ULONG length, PVOID context, PVOID entry)
{
    (void)entry;
    ++calls;
    lastType = type; lastLength = length; lastNameNull = name == NULL;
    memset(lastData, 0, sizeof(lastData));
    if (data && length <= sizeof(lastData)) memcpy(lastData, data, length);
    if (context) ++*(int *)context;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI refuse(PWSTR name, ULONG type, PVOID data, ULONG length, PVOID context, PVOID entry)
{
    (void)name; (void)type; (void)data; (void)length; (void)context; (void)entry;
    return STATUS_INVALID_PARAMETER;
}

static void resetTable(RTL_QUERY_REGISTRY_TABLE *t, int n) { memset(t, 0, sizeof(*t) * n); }

static void testQueryTable(void)
{
    QUERYTABLE query = service("RtlQueryRegistryValues");
    WRITEVALUE write = service("RtlWriteRegistryValue");
    RTL_QUERY_REGISTRY_TABLE t[6];
    ULONG d = 5, got = 0, def = 7;
    UCHAR bin[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    UNICODE_STRING s;
    WCHAR small[3];
    ULONG positive[6], negative[3];
    int counted = 0;
    HANDLE h;
    static const WCHAR multi[] = { 'a', 0, 'b', 'c', 0, 0 };

    CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", u"DwordV", REG_DWORD, &d, 4) == STATUS_SUCCESS);
    CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", u"Str", REG_SZ, (PVOID)u"hello", 12) == STATUS_SUCCESS);
    CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", u"Multi", REG_MULTI_SZ, (PVOID)multi, sizeof(multi)) == STATUS_SUCCESS);
    CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", u"Bin", REG_BINARY, bin, 8) == STATUS_SUCCESS);
    CHECK(write(RTL_REGISTRY_SERVICES, u"Drv\\Params", u"Inner", REG_DWORD, &def, 4) == STATUS_SUCCESS);
    CHECK(at(&machine, "System\\CurrentControlSet\\Services\\Drv\\Params") != NULL);

    /* RtlDeleteRegistryValue: the value, a missing one, a missing key (not made). */
    {
        NTSTATUS (*delete)(ULONG, PCWSTR, PCWSTR) = service("RtlDeleteRegistryValue");
        CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", u"Gone", REG_DWORD, &d, 4) == STATUS_SUCCESS);
        CHECK(delete(RTL_REGISTRY_SERVICES, u"Drv", u"Gone") == STATUS_SUCCESS);
        CHECK(delete(RTL_REGISTRY_SERVICES, u"Drv", u"Gone") == STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(delete(RTL_REGISTRY_SERVICES, u"NoKey", u"Gone") == STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(at(&machine, "System\\CurrentControlSet\\Services\\NoKey") == NULL);
        CHECK(delete(99, u"Drv", u"Gone") == STATUS_INVALID_PARAMETER);
    }

    /* A value name too long for a UNICODE_STRING is refused, not wrapped to
     * a short (empty) length that would write or delete the default value. */
    {
        static WCHAR longName[0x8001];
        NTSTATUS (*delete)(ULONG, PCWSTR, PCWSTR) = service("RtlDeleteRegistryValue");
        ULONG i;
        CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", u"", REG_DWORD, &def, 4) == STATUS_SUCCESS);
        for (i = 0; i < 0x8000; ++i) longName[i] = 'x';
        longName[0x8000] = 0;
        CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", longName, REG_DWORD, &d, 4) == STATUS_NAME_TOO_LONG);
        CHECK(delete(RTL_REGISTRY_SERVICES, u"Drv", longName) == STATUS_NAME_TOO_LONG);
        resetTable(t, 6);
        got = 0;
        t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u""; t[0].EntryContext = &got;
        CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS && got == 7);
        /* The default value is removed again: the enumeration below counts the named ones. */
        CHECK(delete(RTL_REGISTRY_SERVICES, u"Drv", u"") == STATUS_SUCCESS);
    }

    /* DIRECT: a ULONG, an allocated string, a default. */
    resetTable(t, 6);
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u"DwordV"; t[0].EntryContext = &got;
    memset(&s, 0, sizeof(s));
    t[1].Flags = RTL_QUERY_REGISTRY_DIRECT; t[1].Name = u"Str"; t[1].EntryContext = &s;
    t[2].Flags = RTL_QUERY_REGISTRY_DIRECT; t[2].Name = u"Absent"; t[2].EntryContext = &def;
    t[2].DefaultType = REG_DWORD; t[2].DefaultData = &d; t[2].DefaultLength = 4;
    def = 0;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS);
    CHECK(got == 5 && def == 5);
    CHECK(s.Buffer && s.Length == 10 && s.MaximumLength == 12 && wideIs(s.Buffer, "hello"));
    ((void (*)(PUNICODE_STRING))service("RtlFreeUnicodeString"))(&s);
    CHECK(s.Buffer == NULL);

    /* DIRECT into a caller's buffer that is too small. */
    resetTable(t, 6);
    s.Buffer = small; s.Length = 0; s.MaximumLength = sizeof(small);
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u"Str"; t[0].EntryContext = &s;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_BUFFER_TOO_SMALL);

    /* DIRECT binary: positive size takes length and type, negative data only. */
    resetTable(t, 6);
    positive[0] = sizeof(positive);
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u"Bin"; t[0].EntryContext = positive;
    negative[0] = (ULONG)-(LONG)sizeof(negative);
    t[1].Flags = RTL_QUERY_REGISTRY_DIRECT; t[1].Name = u"Bin"; t[1].EntryContext = negative;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS);
    CHECK(positive[0] == 8 && positive[1] == REG_BINARY && !memcmp(&positive[2], bin, 8));
    CHECK(!memcmp(negative, bin, 8));
    resetTable(t, 6);
    positive[0] = 12;
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u"Bin"; t[0].EntryContext = positive;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_BUFFER_TOO_SMALL);

    /* A routine on REG_MULTI_SZ: one call per string, or one with NOEXPAND. */
    resetTable(t, 6);
    calls = 0;
    t[0].QueryRoutine = record; t[0].Name = u"Multi";
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS);
    CHECK(calls == 2 && lastType == REG_SZ && lastLength == 6 && wideIs(lastData, "bc"));
    calls = 0;
    t[0].Flags = RTL_QUERY_REGISTRY_NOEXPAND;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS);
    CHECK(calls == 1 && lastType == REG_MULTI_SZ && lastLength == 12);

    /* REQUIRED missing; a REG_SZ default of length 0 measured. */
    resetTable(t, 6);
    t[0].QueryRoutine = record; t[0].Name = u"Absent"; t[0].Flags = RTL_QUERY_REGISTRY_REQUIRED;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_OBJECT_NAME_NOT_FOUND);
    resetTable(t, 6);
    calls = 0;
    t[0].QueryRoutine = record; t[0].Name = u"Absent";
    t[0].DefaultType = REG_SZ; t[0].DefaultData = (PVOID)u"dflt";
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS);
    CHECK(calls == 1 && lastType == REG_SZ && lastLength == 10 && wideIs(lastData, "dflt"));
    resetTable(t, 6);
    calls = 0;
    t[0].QueryRoutine = record; t[0].Name = u"Absent";
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS && calls == 0);

    /* SUBKEY, then TOPKEY back to the base key. */
    resetTable(t, 6);
    got = 0; def = 0;
    t[0].Flags = RTL_QUERY_REGISTRY_SUBKEY; t[0].Name = u"Params";
    t[1].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_REQUIRED; t[1].Name = u"Inner"; t[1].EntryContext = &got;
    t[2].Flags = RTL_QUERY_REGISTRY_TOPKEY | RTL_QUERY_REGISTRY_DIRECT; t[2].Name = u"DwordV"; t[2].EntryContext = &def;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS);
    CHECK(got == 7);
    /* A TOPKEY entry is only a key change; its value comes from the next. */
    resetTable(t, 6);
    def = 0;
    t[0].Flags = RTL_QUERY_REGISTRY_SUBKEY; t[0].Name = u"Params";
    t[1].Flags = RTL_QUERY_REGISTRY_TOPKEY;  t[1].Name = u"x";
    t[2].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_REQUIRED; t[2].Name = u"DwordV"; t[2].EntryContext = &def;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS && def == 5);
    resetTable(t, 6);
    t[0].Flags = RTL_QUERY_REGISTRY_SUBKEY | RTL_QUERY_REGISTRY_REQUIRED; t[0].Name = u"NoSuch";
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_OBJECT_NAME_NOT_FOUND);

    /* Enumerating every value, a NOVALUE call, and a routine's refusal. */
    resetTable(t, 6);
    counted = 0;
    t[0].QueryRoutine = record; t[0].Flags = RTL_QUERY_REGISTRY_NOEXPAND;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, &counted, NULL) == STATUS_SUCCESS && counted == 4);
    resetTable(t, 6);
    calls = 0;
    t[0].QueryRoutine = record; t[0].Flags = RTL_QUERY_REGISTRY_NOVALUE;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS && calls == 1 && lastNameNull);
    resetTable(t, 6);
    t[0].QueryRoutine = refuse; t[0].Name = u"Str";
    t[1].QueryRoutine = record; t[1].Name = u"Str";
    calls = 0;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_INVALID_PARAMETER && calls == 0);

    /* DELETE removes the value once read. */
    CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", u"Once", REG_DWORD, &d, 4) == STATUS_SUCCESS);
    resetTable(t, 6);
    got = 0;
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_DELETE; t[0].Name = u"Once"; t[0].EntryContext = &got;
    CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS && got == 5);
    CHECK(findValue(at(&machine, "System\\CurrentControlSet\\Services\\Drv"), "Once") == NULL);

    /* An absent key: an error, unless optional, when defaults still apply. */
    resetTable(t, 6);
    got = 0;
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u"DwordV"; t[0].EntryContext = &got;
    t[0].DefaultType = REG_DWORD; t[0].DefaultData = &def; t[0].DefaultLength = 4;
    def = 9;
    CHECK(query(RTL_REGISTRY_SERVICES, u"NoDrv", t, NULL, NULL) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(query(RTL_REGISTRY_SERVICES | RTL_REGISTRY_OPTIONAL, u"NoDrv", t, NULL, NULL) == STATUS_SUCCESS && got == 9);

    /* RTL_REGISTRY_HANDLE: the path is an open key's handle. */
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\Drv", FALSE, &h) == STATUS_SUCCESS);
    resetTable(t, 6);
    got = 0;
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u"DwordV"; t[0].EntryContext = &got;
    CHECK(query(RTL_REGISTRY_HANDLE, (PCWSTR)h, t, NULL, NULL) == STATUS_SUCCESS && got == 5);
    CHECK(query(RTL_REGISTRY_HANDLE, (PCWSTR)(ULONG_PTR)404, t, NULL, NULL) == STATUS_INVALID_HANDLE);
    closeHandle(h);
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\NewByAnsi", FALSE, &h) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\NewByAnsi", TRUE, &h) == STATUS_SUCCESS);
    CHECK(at(&machine, "Software\\NewByAnsi") != NULL);
    closeHandle(h);
}

static void testStrings(void)
{
    VOID (*initString)(PSTRING, PCSZ) = service("RtlInitString");
    VOID (*copyU)(PUNICODE_STRING, PCUNICODE_STRING) = service("RtlCopyUnicodeString");
    NTSTATUS (*appendZ)(PUNICODE_STRING, PCWSTR) = service("RtlAppendUnicodeToString");
    NTSTATUS (*appendU)(PUNICODE_STRING, PCUNICODE_STRING) = service("RtlAppendUnicodeStringToString");
    NTSTATUS (*a2u)(PUNICODE_STRING, PCANSI_STRING, BOOLEAN) = service("RtlAnsiStringToUnicodeString");
    NTSTATUS (*u2a)(PANSI_STRING, PCUNICODE_STRING, BOOLEAN) = service("RtlUnicodeStringToAnsiString");
    VOID (*freeU)(PUNICODE_STRING) = service("RtlFreeUnicodeString");
    VOID (*freeA)(PANSI_STRING) = service("RtlFreeAnsiString");
    NTSTATUS (*i2u)(ULONG, ULONG, PUNICODE_STRING) = service("RtlIntegerToUnicodeString");
    NTSTATUS (*u2i)(PCUNICODE_STRING, ULONG, PULONG) = service("RtlUnicodeStringToInteger");
    LONG (*compare)(PCUNICODE_STRING, PCUNICODE_STRING, BOOLEAN) = service("RtlCompareUnicodeString");
    BOOLEAN (*equal)(PCUNICODE_STRING, PCUNICODE_STRING, BOOLEAN) = service("RtlEqualUnicodeString");
    WCHAR (*upcase)(WCHAR) = service("RtlUpcaseUnicodeChar");
    NTSTATUS (*upcaseU)(PUNICODE_STRING, PCUNICODE_STRING, BOOLEAN) = service("RtlUpcaseUnicodeString");
    ANSI_STRING a, b;
    UNICODE_STRING u, w, x;
    WCHAR buf[8];
    char nb[4];
    ULONG value;
    static const WCHAR high[] = { 'A', 0xe9, 0x4e2d, 0 };

    initString(&a, "abc\xe9");
    CHECK(a.Length == 4 && a.MaximumLength == 5);
    initString(&b, NULL);
    CHECK(b.Length == 0 && b.MaximumLength == 0 && b.Buffer == NULL);

    CHECK(a2u(&u, &a, TRUE) == STATUS_SUCCESS);
    CHECK(u.Length == 8 && u.MaximumLength == 10 && u.Buffer[3] == '?' && u.Buffer[4] == 0);
    /* RtlUpcaseUnicodeString: each character as RtlUpcaseUnicodeChar folds
     * it, into a string allocated (terminated) or given (too short refused). */
    {
        static WCHAR mixed[] = { 'a', 'B', 0xe9, 0x4e2d, '1', 0 };
        UNICODE_STRING src, up, given;
        WCHAR room[6];
        int k;
        src.Buffer = mixed; src.Length = 10; src.MaximumLength = 12;
        CHECK(upcaseU(&up, &src, TRUE) == STATUS_SUCCESS && up.Length == 10 && up.MaximumLength == 12 && up.Buffer[5] == 0);
        for (k = 0; k < 5; ++k) CHECK(up.Buffer[k] == upcase(mixed[k]));
        CHECK(up.Buffer[0] == 'A' && up.Buffer[1] == 'B' && up.Buffer[4] == '1');
        freeU(&up);
        given.Buffer = room; given.Length = 0; given.MaximumLength = 8;
        CHECK(upcaseU(&given, &src, FALSE) == STATUS_BUFFER_OVERFLOW && given.Length == 0);
        given.MaximumLength = 10;
        CHECK(upcaseU(&given, &src, FALSE) == STATUS_SUCCESS && given.Length == 10 && room[0] == 'A');
        CHECK(upcaseU(&given, &given, FALSE) == STATUS_SUCCESS && room[1] == 'B');   /* in place */
        /* The longest counted string: exactly its length, unterminated. */
        {
            WCHAR *big = calloc(0x7fff, sizeof(WCHAR));
            CHECK(big != NULL);
            if (big) {
                big[0] = 'q';
                src.Buffer = big; src.Length = 0xfffe; src.MaximumLength = 0xfffe;
                CHECK(upcaseU(&up, &src, TRUE) == STATUS_SUCCESS && up.Length == 0xfffe && up.MaximumLength == 0xfffe && up.Buffer[0] == 'Q');
                freeU(&up);
                free(big);
            }
        }
    }
    w.Buffer = buf; w.Length = 0; w.MaximumLength = 6;
    CHECK(a2u(&w, &a, FALSE) == STATUS_BUFFER_OVERFLOW);
    w.MaximumLength = sizeof(buf);
    CHECK(a2u(&w, &a, FALSE) == STATUS_SUCCESS && w.Length == 8 && buf[4] == 0);
    freeU(&u);
    CHECK(u.Buffer == NULL && u.Length == 0);

    x = us(high);
    CHECK(u2a(&a, &x, TRUE) == STATUS_SUCCESS);
    CHECK(a.Length == 3 && !memcmp(a.Buffer, "A??", 4));
    freeA(&a);
    CHECK(a.Buffer == NULL);
    b.Buffer = nb; b.Length = 0; b.MaximumLength = 2;
    CHECK(u2a(&b, &x, FALSE) == STATUS_BUFFER_OVERFLOW);

    w.Buffer = buf; w.Length = 0; w.MaximumLength = 6;
    x = us(u"abcdef");
    copyU(&w, &x);
    CHECK(w.Length == 6 && buf[2] == 'c');
    copyU(&w, NULL);
    CHECK(w.Length == 0);
    w.MaximumLength = sizeof(buf);
    CHECK(appendZ(&w, u"ab") == STATUS_SUCCESS && w.Length == 4 && buf[2] == 0);
    x = us(u"cd");
    CHECK(appendU(&w, &x) == STATUS_SUCCESS && w.Length == 8 && buf[3] == 'd');
    CHECK(appendZ(&w, u"efghij") == STATUS_BUFFER_TOO_SMALL && w.Length == 8);

    w.Length = 0; w.MaximumLength = sizeof(buf);
    CHECK(i2u(0x1f, 16, &w) == STATUS_SUCCESS && w.Length == 4 && buf[0] == '1' && buf[1] == 'F' && buf[2] == 0);
    CHECK(i2u(1234, 0, &w) == STATUS_SUCCESS && w.Length == 8 && buf[3] == '4');
    CHECK(i2u(5, 2, &w) == STATUS_SUCCESS && w.Length == 6 && buf[0] == '1' && buf[1] == '0');
    CHECK(i2u(5, 7, &w) == STATUS_INVALID_PARAMETER);
    w.MaximumLength = 4;
    CHECK(i2u(123456, 10, &w) == STATUS_BUFFER_OVERFLOW);

    x = us(u"0x1F"); CHECK(u2i(&x, 0, &value) == STATUS_SUCCESS && value == 0x1f);
    x = us(u"  -12"); CHECK(u2i(&x, 10, &value) == STATUS_SUCCESS && value == (ULONG)-12);
    x = us(u"101"); CHECK(u2i(&x, 2, &value) == STATUS_SUCCESS && value == 5);
    x = us(u"77z"); CHECK(u2i(&x, 8, &value) == STATUS_SUCCESS && value == 63);
    CHECK(u2i(&x, 3, &value) == STATUS_INVALID_PARAMETER);

    x = us(u"Hello"); w = us(u"hELLO"); u = us(u"Help");
    CHECK(compare(&x, &w, TRUE) == 0 && compare(&x, &w, FALSE) != 0);
    CHECK(equal(&x, &w, TRUE) && !equal(&x, &w, FALSE) && !equal(&x, &u, TRUE));
    CHECK(compare(&u, &x, FALSE) > 0 && compare(&x, &u, FALSE) < 0);
    w = us(u"Hell");
    CHECK(compare(&w, &x, FALSE) < 0);
    CHECK(upcase('q') == 'Q' && upcase(0xe9) == 0xc9 && upcase(0xf7) == 0xf7 && upcase('1') == '1');
}

static void testConversions(void)
{
    UNICODE_STRING u = us(u"Ab\xe9");
    char out[8];
    WCHAR wide[8];
    USHORT length = 0;
    static const WCHAR big[] = { 0x263a, 'x', 0 };
    CHECK(!WkUnicodeToAnsi(&u, out, sizeof(out)));          /* ASCII only */
    u = us(u"Abe");
    CHECK(WkUnicodeToAnsi(&u, out, sizeof(out)) && !strcmp(out, "Abe"));
    CHECK(!WkUnicodeToAnsi(&u, out, 3));
    u = us(big);
    CHECK(!WkUnicodeToAnsi(&u, out, sizeof(out)));
    CHECK(WkUnicodeToAnsi(NULL, out, sizeof(out)) && out[0] == 0);
    CHECK(!WkAnsiToUnicode("q\xf0", wide, sizeof(wide), &length));
    CHECK(WkAnsiToUnicode("qr", wide, sizeof(wide), &length) && length == 4 && wide[1] == 'r' && wide[2] == 0);
    CHECK(!WkAnsiToUnicode("abcdefgh", wide, sizeof(wide), &length));
}

/* ZwQueryKey, ZwEnumerateKey's other forms and ZwDeleteKey. */
static void testKeys(void)
{
    CREATEKEY create = (CREATEKEY)service("ZwCreateKey");
    OPENKEY open = (OPENKEY)service("ZwOpenKey");
    SETVALUE set = (SETVALUE)service("ZwSetValueKey");
    ENUMKEY enumerate = (ENUMKEY)service("ZwEnumerateKey");
    typedef NTSTATUS (*QUERYKEY)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG);
    QUERYKEY query = (QUERYKEY)service("ZwQueryKey");
    NTSTATUS (*delete)(HANDLE) = (NTSTATUS (*)(HANDLE))service("ZwDeleteKey");
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name = us(u"\\Registry\\Machine\\Software\\Query\\");
    HANDLE top, sub, other, root;
    ULONG got = 0, four = 4;
    union { LARGE_INTEGER align; UCHAR bytes[256]; } b;
    KEY_BASIC_INFORMATION *basic = (KEY_BASIC_INFORMATION *)b.bytes;
    KEY_NODE_INFORMATION *node = (KEY_NODE_INFORMATION *)b.bytes;
    KEY_FULL_INFORMATION *full = (KEY_FULL_INFORMATION *)b.bytes;
    const ULONG fullBytes = (ULONG)offsetof(KEY_FULL_INFORMATION, Class);
    int before = outstanding;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.ObjectName = &name;
    CHECK(create(&top, 0, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    oa.RootDirectory = top;
    name = us(u"LongName");
    CHECK(create(&sub, 0, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    name = us(u"Two");
    CHECK(create(&other, 0, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    closeHandle(other);
    name = us(u"Number");
    CHECK(set(top, &name, 0, 4, &four, 4) == STATUS_SUCCESS);
    name = us(u"Text");
    CHECK(set(top, &name, 0, 1, (PVOID)u"abcd", 10) == STATUS_SUCCESS);
    CHECK(query(top, KeyBasicInformation, &b, sizeof(b), &got) == STATUS_SUCCESS && basic->NameLength == 10 && !memcmp(basic->Name, u"Query", 10));
    CHECK(query(sub, KeyNodeInformation, &b, sizeof(b), &got) == STATUS_SUCCESS && node->NameLength == 16 &&
          node->ClassOffset == 0xffffffffu && !node->ClassLength && !memcmp(node->Name, u"LongName", 16) &&
          got == offsetof(KEY_NODE_INFORMATION, Name) + 16);
    CHECK(query(sub, KeyNodeInformation, &b, got - 2, &got) == STATUS_BUFFER_OVERFLOW);
    CHECK(query(top, KeyFullInformation, &b, sizeof(b), &got) == STATUS_SUCCESS && got == fullBytes && full->SubKeys == 2 &&
          full->MaxNameLen == 16 && full->Values == 2 && full->MaxValueNameLen == 12 && full->MaxValueDataLen == 10);
    CHECK(query(top, KeyFullInformation, &b, fullBytes - 1, &got) == STATUS_BUFFER_TOO_SMALL && got == fullBytes);
    CHECK(query(top, (KEY_INFORMATION_CLASS)9, &b, sizeof(b), &got) == STATUS_INVALID_PARAMETER);
    CHECK(query((HANDLE)(ULONG_PTR)0x3fc, KeyBasicInformation, &b, sizeof(b), &got) == STATUS_INVALID_HANDLE);
    /* Two was made last: the model lists it first. */
    CHECK(enumerate(top, 1, KeyNodeInformation, &b, sizeof(b), &got) == STATUS_SUCCESS && node->NameLength == 16);
    CHECK(enumerate(top, 0, KeyFullInformation, &b, sizeof(b), &got) == STATUS_SUCCESS && !full->SubKeys && !full->Values);
    CHECK(enumerate(top, 2, KeyFullInformation, &b, sizeof(b), &got) == STATUS_NO_MORE_ENTRIES);
    /* The root's own name, and that it is not deleted. */
    oa.RootDirectory = NULL;
    name = us(u"\\Registry\\Machine");
    CHECK(open(&root, 0, &oa) == STATUS_SUCCESS && query(root, KeyBasicInformation, &b, sizeof(b), &got) == STATUS_SUCCESS &&
          basic->NameLength == 14 && !memcmp(basic->Name, u"MACHINE", 14) && delete(root) == STATUS_CANNOT_DELETE);
    closeHandle(root);
    /* A key with subkeys stays; a deleted key's handles are invalid, all of
     * them, whatever the case of the name they were opened by. */
    CHECK(delete(top) == STATUS_CANNOT_DELETE && at(&machine, "Software\\Query\\Two"));
    name = us(u"\\REGISTRY\\Machine\\software\\query\\LONGNAME");
    CHECK(open(&other, 0, &oa) == STATUS_SUCCESS);
    CHECK(delete(sub) == STATUS_SUCCESS && !at(&machine, "Software\\Query\\LongName"));
    CHECK(query(sub, KeyBasicInformation, &b, sizeof(b), &got) == STATUS_INVALID_HANDLE && delete(other) == STATUS_INVALID_HANDLE);
    oa.RootDirectory = sub;
    name = us(u"Below");
    CHECK(create(&root, 0, &oa, 0, NULL, 0, NULL) == STATUS_INVALID_HANDLE);
    closeHandle(sub);
    closeHandle(other);
    /* Deleted through a name relative to its parent. */
    oa.RootDirectory = top;
    name = us(u"Two");
    CHECK(open(&sub, 0, &oa) == STATUS_SUCCESS && delete(sub) == STATUS_SUCCESS && !at(&machine, "Software\\Query\\Two"));
    closeHandle(sub);
    CHECK(delete(top) == STATUS_SUCCESS && at(&machine, "Software") && !at(&machine, "Software\\Query"));
    closeHandle(top);
    CHECK(outstanding == before);
}

static ULONG notifications[15], callbackOrder[128], orderCount, vetoKind = 99;
static PVOID observedKey;
/* A veto of vetoKind; for a pre-create or pre-open, with vetoName set, only
 * of the key whose name ends with it. */
static const WCHAR *vetoName;
static BOOLEAN vetoes(ULONG kind, PVOID information)
{
    PUNICODE_STRING name;
    ULONG chars, m = 0, i;
    if (kind != vetoKind) return FALSE;
    if (!vetoName || (kind != 10 && kind != 12)) return TRUE;
    name = ((WK_REG_PRE *)information)->CompleteName;
    chars = name->Length / sizeof(WCHAR);
    while (vetoName[m]) ++m;
    if (chars < m) return FALSE;
    for (i = 0; i < m; ++i) if (name->Buffer[chars - m + i] != vetoName[i]) return FALSE;
    return TRUE;
}
static NTSTATUS NTAPI observe(PVOID context, PVOID argument, PVOID information)
{
    ULONG kind = (ULONG)(ULONG_PTR)argument;
    CHECK(kind < 15);
    if (kind >= 15) return STATUS_INVALID_PARAMETER;
    ++notifications[kind];
    if (orderCount < 128) callbackOrder[orderCount++] = (ULONG)(ULONG_PTR)context;
    if (kind == 10 || kind == 12) {
        WK_REG_PRE *pre = information;
        CHECK(pre->CompleteName && pre->CompleteName->Length > 10);
        CHECK(pre->CompleteName->Buffer[0] == '\\');
    } else if (kind == 11 || kind == 13) {
        WK_REG_POST *post = information;
        CHECK(post->CompleteName && (NT_SUCCESS(post->Status) ? post->Object != NULL : post->Object == NULL));
        if (post->Object) observedKey = post->Object;
    } else {
        CHECK(((WK_REG_OBJECT *)information)->Object == observedKey);
        if (kind == 1) {
            WK_REG_SET *set = information;
            CHECK(set->Type == REG_DWORD && set->DataSize == 4 && set->TitleIndex == 7);
            CHECK(set->ValueName->Length == 2 && *(PULONG)set->Data == 42);
        } else if (kind == 2) CHECK(((WK_REG_DELETE_VALUE *)information)->ValueName->Length == 2);
        else if (kind == 5 || kind == 6) CHECK(((WK_REG_ENUM *)information)->Index == 0);
        else if (kind == 7) CHECK(((WK_REG_QUERY *)information)->Class == KeyBasicInformation);
        else if (kind == 8) CHECK(((WK_REG_QUERY_VALUE *)information)->Class == KeyValuePartialInformation);
    }
    return vetoes(kind, information) ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
}
static NTSTATUS NTAPI observeRtl(PVOID context, PVOID argument, PVOID information)
{
    ULONG kind = (ULONG)(ULONG_PTR)argument;
    (void)context; (void)information;
    CHECK(kind < 15);
    if (kind < 15) ++notifications[kind];
    return vetoes(kind, information) ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
}
static HANDLE closeInCallback;
static NTSTATUS NTAPI closeDuringQuery(PVOID context, PVOID argument, PVOID information)
{
    (void)context; (void)information;
    if ((ULONG_PTR)argument == 7) {
        long before = outstanding;
        closeHandle(closeInCallback);
        CHECK(outstanding == before); /* the callback's object remains held */
    }
    return STATUS_SUCCESS;
}
static void testCallbacks(void)
{
    typedef NTSTATUS (*REGISTER)(WK_REG_CALLBACK, PVOID, PLARGE_INTEGER);
    typedef NTSTATUS (*UNREGISTER)(LARGE_INTEGER);
    typedef NTSTATUS (*KEY_OPERATION)(HANDLE);
    REGISTER add = service("CmRegisterCallback");
    UNREGISTER remove = service("CmUnRegisterCallback");
    CREATEKEY create = service("ZwCreateKey");
    OPENKEY open = service("ZwOpenKey");
    SETVALUE set = service("ZwSetValueKey");
    QUERYVALUE queryValue = service("ZwQueryValueKey");
    DELVALUE deleteValue = service("ZwDeleteValueKey");
    ENUMKEY enumKey = service("ZwEnumerateKey");
    ENUMVALUE enumValue = service("ZwEnumerateValueKey");
    typedef NTSTATUS (*QUERYKEY)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG);
    QUERYKEY queryKey = service("ZwQueryKey");
    KEY_OPERATION flush = service("ZwFlushKey"), deleteKey = service("ZwDeleteKey");
    LARGE_INTEGER first, second, bad;
    UNICODE_STRING name = us(u"\\Registry\\Machine\\Software\\Callbacks"), valueName = us(u"V");
    OBJECT_ATTRIBUTES attributes;
    HANDLE key, other, wrong;
    ULONG data = 42, needed;
    UCHAR buffer[128];
    ULONG_PTR keyRecord;
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    CHECK(add(NULL, NULL, &first) == STATUS_INVALID_PARAMETER);
    CHECK(add(observe, (PVOID)1, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(add(observe, (PVOID)1, &first) == STATUS_SUCCESS);
    CHECK(add(observe, (PVOID)2, &second) == STATUS_SUCCESS && first.QuadPart != second.QuadPart);
    CHECK(create(&key, KEY_ALL_ACCESS, &attributes, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    CHECK(orderCount == 4 && callbackOrder[0] == 1 && callbackOrder[1] == 2 && callbackOrder[2] == 1 && callbackOrder[3] == 2);
    CHECK(WkHandleLookup(key, WK_HANDLE_KEY, &keyRecord) && observedKey == (PVOID)keyRecord);
    CHECK(flush(key) == STATUS_SUCCESS && flushedKey != 0);
    platformKind = 2;
    CHECK(flush(key) == STATUS_NOT_IMPLEMENTED);
    platformKind = 1;
    wrong = WkHandleCreate(WK_HANDLE_OBJECT, 123);
    flushedKey = 0;
    CHECK(flush(wrong) == STATUS_INVALID_HANDLE && flushedKey == 0);
    { UCHAR kind; ULONG_PTR record; WkHandleRemove(wrong, &kind, &record); }
    vetoKind = 1;
    orderCount = 0;
    CHECK(set(key, &valueName, 7, REG_DWORD, &data, 4) == STATUS_INVALID_PARAMETER);
    CHECK(orderCount == 1 && !findValue(at(&machine, "Software\\Callbacks"), "V"));
    vetoKind = 99;
    CHECK(set(key, &valueName, 7, REG_DWORD, &data, 4) == STATUS_SUCCESS);
    CHECK(queryValue(key, &valueName, KeyValuePartialInformation, buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(queryKey(key, KeyBasicInformation, buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(enumKey(key, 0, KeyBasicInformation, buffer, sizeof(buffer), &needed) == STATUS_NO_MORE_ENTRIES);
    CHECK(enumValue(key, 0, KeyValueBasicInformation, buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(deleteValue(key, &valueName) == STATUS_SUCCESS);
    CHECK(open(&other, KEY_READ, &attributes) == STATUS_SUCCESS);
    closeHandle(other);
    /* The same backend object is kept for the original handle's operations. */
    observedKey = (PVOID)keyRecord;
    CHECK(deleteKey(key) == STATUS_SUCCESS);
    flushedKey = 0;
    CHECK(flush(key) == STATUS_INVALID_HANDLE && flushedKey == 0);
    closeHandle(key);
    CHECK(notifications[0] == 2 && notifications[1] == 3 && notifications[2] == 2);
    CHECK(notifications[5] == 2 && notifications[6] == 2 && notifications[7] == 2 && notifications[8] == 2);
    CHECK(notifications[10] == 2 && notifications[11] == 2 && notifications[12] == 2 && notifications[13] == 2 && notifications[14] == 4);
    bad.QuadPart = -1;
    CHECK(remove(bad) == STATUS_INVALID_PARAMETER);
    CHECK(remove(first) == STATUS_SUCCESS && remove(first) == STATUS_INVALID_PARAMETER);
    CHECK(remove(second) == STATUS_SUCCESS);
    /* Every bound RTL name reaches the same callbacks. */
    memset(notifications, 0, sizeof(notifications));
    CHECK(add(observeRtl, (PVOID)1, &first) == STATUS_SUCCESS);
    { KEYCALL make = service("RtlCreateRegistryKey");
      CHECK(make(RTL_REGISTRY_SERVICES, (PWSTR)u"CallbackRtl") == STATUS_SUCCESS); }
    CHECK(notifications[10] == 1 && notifications[11] == 1 && notifications[14] == 1);
    { WRITEVALUE write = service("RtlWriteRegistryValue");
      typedef NTSTATUS (*DELETEVALUE)(ULONG, PCWSTR, PCWSTR);
      DELETEVALUE erase = service("RtlDeleteRegistryValue");
      QUERYTABLE query = service("RtlQueryRegistryValues");
      KEYCALL check = service("RtlCheckRegistryKey");
      RTL_QUERY_REGISTRY_TABLE table[3];
      ULONG got = 0;
      memset(table, 0, sizeof(table));
      table[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_DELETE;
      table[0].Name = u"V"; table[0].EntryContext = &got;
      CHECK(write(RTL_REGISTRY_SERVICES, u"CallbackRtl", u"V", REG_DWORD, &data, 4) == STATUS_SUCCESS);
      CHECK(check(RTL_REGISTRY_SERVICES, (PWSTR)u"CallbackRtl") == STATUS_SUCCESS);
      vetoKind = 2;
      CHECK(query(RTL_REGISTRY_SERVICES, u"CallbackRtl", table, NULL, NULL) == STATUS_INVALID_PARAMETER && got == data);
      vetoKind = 99;
      /* A non-required SUBKEY whose pre-open is vetoed ends the query with
       * the veto's status; the entries after it are not processed. Only the
       * subkey's open is vetoed, the base key's goes through. */
      memset(table, 0, sizeof(table));
      got = 0;
      table[0].Flags = RTL_QUERY_REGISTRY_SUBKEY; table[0].Name = u"Nowhere";
      table[1].Flags = RTL_QUERY_REGISTRY_DIRECT; table[1].Name = u"V"; table[1].EntryContext = &got;
      vetoKind = 12; vetoName = u"Nowhere";
      CHECK(query(RTL_REGISTRY_SERVICES, u"CallbackRtl", table, NULL, NULL) == STATUS_INVALID_PARAMETER && got == 0);
      /* With a routine on the vetoed SUBKEY, the routine is not called and
       * the query still ends with the veto's status. */
      memset(table, 0, sizeof(table));
      got = 0; calls = 0;
      table[0].Flags = RTL_QUERY_REGISTRY_SUBKEY; table[0].Name = u"Nowhere"; table[0].QueryRoutine = record;
      table[1].Flags = RTL_QUERY_REGISTRY_DIRECT; table[1].Name = u"V"; table[1].EntryContext = &got;
      CHECK(query(RTL_REGISTRY_SERVICES, u"CallbackRtl", table, NULL, NULL) == STATUS_INVALID_PARAMETER && got == 0 && calls == 0);
      /* The same with NOVALUE, which would call the routine once if the veto
       * were passed over. */
      memset(table, 0, sizeof(table));
      got = 0; calls = 0;
      table[0].Flags = RTL_QUERY_REGISTRY_SUBKEY | RTL_QUERY_REGISTRY_NOVALUE; table[0].Name = u"Nowhere"; table[0].QueryRoutine = record;
      table[1].Flags = RTL_QUERY_REGISTRY_DIRECT; table[1].Name = u"V"; table[1].EntryContext = &got;
      CHECK(query(RTL_REGISTRY_SERVICES, u"CallbackRtl", table, NULL, NULL) == STATUS_INVALID_PARAMETER && got == 0 && calls == 0);
      /* Not vetoed, the missing subkey is passed over. */
      vetoKind = 99; vetoName = NULL;
      CHECK(query(RTL_REGISTRY_SERVICES, u"CallbackRtl", table, NULL, NULL) == STATUS_SUCCESS && got == 0);
      CHECK(erase(RTL_REGISTRY_SERVICES, u"CallbackRtl", u"V") == STATUS_SUCCESS);
      CHECK(notifications[1] > 0 && notifications[2] > 0 && notifications[8] > 0 && notifications[12] > 0);
    }

    CHECK(remove(first) == STATUS_SUCCESS);
    CHECK(add(closeDuringQuery, NULL, &first) == STATUS_SUCCESS);
    { long before = outstanding;
      CHECK(create(&closeInCallback, KEY_ALL_ACCESS, &attributes, 0, NULL, 0, NULL) == STATUS_SUCCESS);
      CHECK(queryKey(closeInCallback, KeyBasicInformation, buffer, sizeof(buffer), &needed) == STATUS_INVALID_HANDLE);
      CHECK(outstanding == before);
    }
    CHECK(remove(first) == STATUS_SUCCESS);
}

/* Counted fakes for regUserRootResolve, the host's RTL_REGISTRY_USER
 * resolver over hooks: the token, the user buffer and the converted text
 * are distinct, each release and free counted. */
static int rootSystem, rootRefNull, rootQueryFail, rootConvertFail;
static int rootToken, rootUser;
static int rootReleases, rootUserFrees, rootTextFrees, rootLogs, rootQueries, rootConverts;
static WCHAR rootSid[] = u"S-1-5-21-42";
static WCHAR rootText[64];
static BOOLEAN rootIsSystem(void) { return rootSystem; }
static PVOID rootReference(void) { return rootRefNull ? NULL : (PVOID)&rootToken; }
static NTSTATUS rootQuery(PVOID token, PVOID *user)
{
    ++rootQueries;
    if (rootQueryFail) return STATUS_INVALID_PARAMETER;
    if (token == (PVOID)&rootToken) *user = (PVOID)&rootUser;
    return STATUS_SUCCESS;
}
static NTSTATUS rootConvert(PUNICODE_STRING text, PVOID sid)
{
    ULONG n = 0;
    ++rootConverts;
    if (rootConvertFail) return STATUS_INVALID_PARAMETER;
    if (sid == (PVOID)rootSid) {
        while (rootSid[n]) { rootText[n] = rootSid[n]; ++n; }
        rootText[n] = 0;
        text->Buffer = rootText;
        text->Length = (USHORT)(n * 2);
        text->MaximumLength = (USHORT)(n * 2 + 2);
    }
    return STATUS_SUCCESS;
}
static PVOID rootUserSid(PVOID user) { return user == (PVOID)&rootUser ? (PVOID)rootSid : NULL; }
static void rootFreeUser(PVOID user) { if (user == (PVOID)&rootUser) ++rootUserFrees; }
static void rootRelease(PVOID token) { if (token == (PVOID)&rootToken) ++rootReleases; }
static void rootFreeText(PUNICODE_STRING text) { if (text->Buffer) ++rootTextFrees; }
static void rootLog(const char *text) { (void)text; ++rootLogs; }
static const WK_USER_ROOT_OPS rootBaseOps = {
    rootIsSystem, rootReference, rootQuery, rootConvert, rootUserSid, rootFreeUser, rootRelease, rootFreeText, rootLog
};

static void testUserRoot(void)
{
    char buffer[96];
    CHECK(regUserRootText(TRUE, NULL, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(regUserRootText(FALSE, NULL, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(regUserRootText(FALSE, u"", buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(regUserRootText(FALSE, u"S-1-5-21-1234567890-1234567890-123456789", buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\S-1-5-21-1234567890-1234567890-123456789"));
    CHECK(regUserRootText(FALSE, u"S-1-5-21-1", buffer, 8) == STATUS_NAME_TOO_LONG);
    CHECK(regUserRootText(FALSE, u"S-1-5-21-1", buffer, 16) == STATUS_NAME_TOO_LONG);
}

static void testUserRootResolve(void)
{
    char buffer[96];
    WK_USER_ROOT_OPS ops;
    /* Success: the SID's root; the token released once, the user buffer
     * freed once and the converted text freed once. */
    ops = rootBaseOps;
    rootSystem = 0; rootRefNull = 0; rootQueryFail = 0; rootConvertFail = 0;
    rootReleases = rootUserFrees = rootTextFrees = rootLogs = rootQueries = rootConverts = 0;
    CHECK(regUserRootResolve(&ops, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\S-1-5-21-42"));
    CHECK(rootQueries == 1 && rootConverts == 1 && rootReleases == 1 && rootUserFrees == 1 && rootTextFrees == 1 && rootLogs == 0);
    /* The Query hook absent: no query, no user buffer, no text; the token is
     * still released once and the log made. */
    ops = rootBaseOps; ops.Query = NULL;
    rootSystem = 0; rootRefNull = 0; rootQueryFail = 0; rootConvertFail = 0;
    rootReleases = rootUserFrees = rootTextFrees = rootLogs = rootQueries = rootConverts = 0;
    CHECK(regUserRootResolve(&ops, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(rootQueries == 0 && rootConverts == 0 && rootReleases == 1 && rootUserFrees == 0 && rootTextFrees == 0 && rootLogs == 1);
    /* The Convert hook absent: the query is not reached (the SID cannot be
     * made), the token still released once. */
    ops = rootBaseOps; ops.Convert = NULL;
    rootSystem = 0; rootRefNull = 0; rootQueryFail = 0; rootConvertFail = 0;
    rootReleases = rootUserFrees = rootTextFrees = rootLogs = rootQueries = rootConverts = 0;
    CHECK(regUserRootResolve(&ops, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(rootQueries == 0 && rootConverts == 0 && rootReleases == 1 && rootUserFrees == 0 && rootTextFrees == 0 && rootLogs == 1);
    /* Query failing: the user buffer never given, the text never made. */
    ops = rootBaseOps;
    rootSystem = 0; rootRefNull = 0; rootQueryFail = 1; rootConvertFail = 0;
    rootReleases = rootUserFrees = rootTextFrees = rootLogs = rootQueries = rootConverts = 0;
    CHECK(regUserRootResolve(&ops, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(rootQueries == 1 && rootConverts == 0 && rootReleases == 1 && rootUserFrees == 0 && rootTextFrees == 0 && rootLogs == 1);
    /* Convert failing: the user buffer freed once, the text never freed. */
    ops = rootBaseOps;
    rootSystem = 0; rootRefNull = 0; rootQueryFail = 0; rootConvertFail = 1;
    rootReleases = rootUserFrees = rootTextFrees = rootLogs = rootQueries = rootConverts = 0;
    CHECK(regUserRootResolve(&ops, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(rootQueries == 1 && rootConverts == 1 && rootReleases == 1 && rootUserFrees == 1 && rootTextFrees == 0 && rootLogs == 1);
    /* Reference answering NULL: nothing referenced, released or freed. */
    ops = rootBaseOps;
    rootSystem = 0; rootRefNull = 1; rootQueryFail = 0; rootConvertFail = 0;
    rootReleases = rootUserFrees = rootTextFrees = rootLogs = rootQueries = rootConverts = 0;
    CHECK(regUserRootResolve(&ops, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(rootQueries == 0 && rootConverts == 0 && rootReleases == 0 && rootUserFrees == 0 && rootTextFrees == 0 && rootLogs == 1);
    /* The system process: no token taken, no log made. */
    ops = rootBaseOps;
    rootSystem = 1; rootRefNull = 0; rootQueryFail = 0; rootConvertFail = 0;
    rootReleases = rootUserFrees = rootTextFrees = rootLogs = rootQueries = rootConverts = 0;
    CHECK(regUserRootResolve(&ops, buffer, sizeof(buffer)) == STATUS_SUCCESS);
    CHECK(!strcmp(buffer, "\\Registry\\User\\.Default"));
    CHECK(rootQueries == 0 && rootConverts == 0 && rootReleases == 0 && rootUserFrees == 0 && rootTextFrees == 0 && rootLogs == 0);
}

int main(void)
{
    testUserRoot();
    testUserRootResolve();
    testPaths();
    testZw();
    testKeys();
    testQueryTable();
    testStrings();
    testConversions();
    testCallbacks();
    CHECK(outstanding == 0);
    CHECK(openKeys == 0);
    freeTree(&machine);
    freeTree(&users);
    if (failures) {
        printf("FAIL: %d of %d registry and string checks failed\n", failures, checks);
        return 1;
    }
    printf("PASS: %d registry and string checks: every RelativeTo mapped, Zw keys and values with short buffers, keys asked and deleted, "
           "RtlQueryRegistryValues direct, routines, defaults, subkeys, deletion and optional keys, "
           "string conversions, no pool block or key left open.\n", checks);
    return 0;
}
