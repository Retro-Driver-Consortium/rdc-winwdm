/* Host test of the stage-2 registry and string module (src/kernel/vxd_reg.c,
 * design record 0004, section 3.8): an in-memory registry with ANSI names
 * and strings stands in for the VMM registry services, and malloc for pool.
 * The VMM handle table and object manager are used directly. Every service is reached
 * through the module's export table, as a hosted driver reaches it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/wait.h>
#include <unistd.h>
#include "vxd_host.h"
#include "wdmdpfilter.h"
#include "vxd_plat31.h"
#include "wdmregabi.h"
#include "wdmregroot.h"
#include "wdxpversion.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
#define CHECK_OK(c) ((c) ? (++checks, 1) : (++checks, ++failures, printf("FAIL line %d: %s\n", __LINE__, #c), 0))

/* ------------------------------------------------------------ pool */

static long outstanding;
static BOOLEAN failAllocation;
static WK_HKEY flushedKey;
static SIZE_T expectedAllocationSize;
static PUCHAR capturedAllocation;
static ULONG platformKind = WK_PLATFORM_95;
static BOOLEAN win95;
BOOLEAN WkPlat31IsWindows95(VOID) { return win95; }
volatile KIRQL WkIrql;
static PWORK_QUEUE_ITEM deferredClose;
static unsigned nativeWrites, nativeCloses, elevatedCloses;
static HANDLE closeDuringNativeRead;
static void closeHandle(HANDLE h);

VOID WvExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    CHECK(type == DelayedWorkQueue && !deferredClose);
    deferredClose = item;
}
ULONG WkPlatKind(VOID) { return platformKind; }
static int interruptsOff;
static int failNextDecode;            /* decoder calls still to fail */
static unsigned decodeCalls, failDecodeCall;   /* the call numbered failDecodeCall fails */
static char lastDecode[64];            /* the bytes of the latest decoder call */
static char failedDecode[64];
#define DBCS_LEAD 0x83
#define DBCS_A 0x30a2                   /* 83 41 */
#define DBCS_TU 0x30c3                  /* 83 61 */
static unsigned encodeCalls;
/* testRegistryAnsi's string data: an unmappable character becomes '_' with
 * the loss flag, as UniToBCS gives the default character, instead of
 * stopping the conversion. */
static BOOLEAN substituteLoss;
ULONGLONG WK_CDECL WkIfsUniToBcs(PSTR target, PCWSTR source, ULONG bytes, ULONG limit, ULONG charSet)
{
    ULONG i, chars = bytes / sizeof(WCHAR), out = 0, flags = 0;
    CHECK(win95 && !charSet && !(bytes % sizeof(WCHAR)) && !interruptsOff);
    ++encodeCalls;
    for (i = 0; i < chars; ++i) {
        ULONG need = source[i] == DBCS_A || source[i] == DBCS_TU ? 2 : 1;
        if (out + need > limit) return 2ULL << 32;
        if (source[i] == 0x20ac) target[out] = (char)0x80;
        else if (source[i] < 0x80 || (source[i] >= 0xc0 && source[i] <= 0xff)) target[out] = (char)source[i];
        else if (need == 2) {
            target[out] = (char)DBCS_LEAD;
            target[out + 1] = source[i] == DBCS_A ? 0x41 : 0x61;
        } else if (substituteLoss) {
            target[out] = '_';
            flags |= 1;
        } else return 1ULL << 32;
        out += need;
    }
    return ((ULONGLONG)flags << 32) | out;
}

ULONGLONG WK_CDECL WkIfsBcsToUni(PWSTR target, PCSTR source, ULONG bytes, ULONG charSet)
{
    ULONG i, out = 0;
    CHECK(win95 && !charSet && !interruptsOff);
    ++decodeCalls;
    for (i = 0; i < bytes && i < sizeof(lastDecode) - 1; ++i) lastDecode[i] = source[i];
    lastDecode[i] = 0;
    if (failNextDecode || decodeCalls == failDecodeCall) {
        if (failNextDecode) --failNextDecode;
        for (i = 0; i < bytes && i < sizeof(failedDecode) - 1; ++i) failedDecode[i] = source[i];
        failedDecode[i] = 0;
        return 1ULL << 32;
    }
    for (i = 0; i < bytes; ++i) {
        UCHAR c = (UCHAR)source[i];
        if (c == DBCS_LEAD && i + 1 < bytes && (UCHAR)source[i + 1] == 0x5c) {
            target[out++] = 0x30bd;     /* 83 5C: a trail byte that is a separator */
            ++i;
        } else if (c == DBCS_LEAD && i + 1 < bytes && ((UCHAR)source[i + 1] == 0x41 || (UCHAR)source[i + 1] == 0x61))
            target[out++] = (UCHAR)source[++i] == 0x41 ? DBCS_A : DBCS_TU;
        else target[out++] = c == 0x80 ? 0x20ac : c;
    }
    return out * sizeof(WCHAR);
}

ULONG WkPlatDisable(VOID) { return (ULONG)interruptsOff++; }
VOID WkPlatRestore(ULONG token) { interruptsOff = (int)token; }
VOID WvKeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state) { (void)type; event->SignalState = state; }
NTSTATUS WvKeWaitForSingleObject(PVOID object, KWAIT_REASON why, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{ (void)object; (void)why; (void)mode; (void)alertable; (void)timeout; abort(); }

PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID p;
    if (failAllocation) return NULL;
    if (expectedAllocationSize) CHECK(bytes == expectedAllocationSize);
    p = calloc(1, bytes ? bytes : 1);
    if (expectedAllocationSize) capturedAllocation = p;
    if (p) ++outstanding;
    return p;
}
VOID WkPoolFree(PVOID address) { if (address) { --outstanding; free(address); } }
BOOLEAN WkSchedHardErrorsDisabled(PVOID thread) { (void)thread; return FALSE; }
void *WkRtlAllocate(unsigned long bytes) { return WkPoolAllocate(bytes); }
void WkRtlPureCall(void) { abort(); }

VOID WkPlatDebug(const char *text) { (void)text; }

/* --------------------------------------------- the in-memory registry */

typedef struct Value { char name[64]; ULONG type; UCHAR data[512]; ULONG bytes; struct Value *next; } Value;
typedef struct Node { char name[64]; struct Node *child, *next; Value *values; } Node;
static Node machine, users, currentUser, config, deletedNode;
static void freeTree(Node *n);
static Node *keys[256];
static int openKeys;
static Node *nodeOf(WK_HKEY k)
{
    if (k == WK_HKEY_LOCAL_MACHINE) return &machine;
    if (k == WK_HKEY_USERS) return &users;
    if (k == WK_HKEY_CURRENT_USER) return &currentUser;
    if (k == WK_HKEY_CURRENT_CONFIG) return &config;
    if (k >= 1 && k < 256) return keys[k];
    return NULL;
}
static int fold1252(unsigned char c)
{
    return c >= 0xc0 && c <= 0xde && c != 0xd7 ? c + 0x20 : tolower(c);
}
static int same(const char *a, const char *b)
{
    while (*a && fold1252((unsigned char)*a) == fold1252((unsigned char)*b)) ++a, ++b;
    return fold1252((unsigned char)*a) == fold1252((unsigned char)*b);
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
static unsigned nativeOpens;
LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    Node *n;
    ++nativeOpens;
    n = walk(nodeOf(parent), subkey ? subkey : "", 0);
    return n ? giveKey(n, result) : WK_ERROR_FILE_NOT_FOUND;
}
static unsigned createCalls;
LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    Node *n = walk(nodeOf(parent), subkey ? subkey : "", 1);
    ++createCalls;
    ++nativeWrites;
    return n ? giveKey(n, result) : WK_ERROR_FILE_NOT_FOUND;
}
LONG WkPlatRegCloseKey(WK_HKEY key)
{
    ++nativeCloses;
    if (WkIrql != PASSIVE_LEVEL) ++elevatedCloses;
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
LONG WkPlatRegFlushKey(WK_HKEY key)
{
    ++nativeWrites;
    flushedKey = key;
    return WK_ERROR_SUCCESS;
}
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    Node *n = nodeOf(key);
    Value *v = n ? findValue(n, name) : NULL;
    if (!v) return WK_ERROR_FILE_NOT_FOUND;
    if (closeDuringNativeRead) {
        HANDLE close = closeDuringNativeRead;
        closeDuringNativeRead = NULL;
        closeHandle(close);
        CHECK(nodeOf(key) == n);
    }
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
    ++nativeWrites;
    /* Windows 95 RegSetValueEx accepts only REG_SZ for an unnamed value. */
    if (!n || bytes > 512 ||
        (platformKind == WK_PLATFORM_95 && (!name || !*name) && type != REG_SZ)) return 87;
    v = findValue(n, name);
    if (!v) { v = calloc(1, sizeof(*v)); strcpy(v->name, name ? name : ""); v->next = n->values; n->values = v; }
    v->type = type; v->bytes = bytes; memcpy(v->data, data, bytes);
    return 0;
}
LONG WkPlatRegDeleteValue(WK_HKEY key, PCSTR name)
{
    Node *n = nodeOf(key);
    Value **p;
    ++nativeWrites;
    if (!n) return 6;
    for (p = &n->values; *p; p = &(*p)->next)
        if (same((*p)->name, name ? name : "")) { Value *v = *p; *p = v->next; free(v); return 0; }
    return WK_ERROR_FILE_NOT_FOUND;
}
LONG WkPlatRegDeleteKey(WK_HKEY parent, PCSTR subkey)
{
    char path[512], *cut;
    Node *holder = nodeOf(parent), **p;
    ++nativeWrites;
    strcpy(path, subkey);
    cut = strrchr(path, '\\');
    if (cut) { *cut = 0; holder = walk(holder, path, 0); }
    if (!holder) return WK_ERROR_FILE_NOT_FOUND;
    for (p = &holder->child; *p; p = &(*p)->next)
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

static void testRegistryAnsi(void)
{
    CREATEKEY create = service("ZwCreateKey");
    SETVALUE set = service("ZwSetValueKey");
    QUERYVALUE query = service("ZwQueryValueKey");
    ENUMVALUE enumerate = service("ZwEnumerateValueKey");
    DELVALUE delete = service("ZwDeleteValueKey");
    UNICODE_STRING path = us(u"\\Registry\\Machine\\Software\\AnsiTest");
    UNICODE_STRING name = us(u"caf\u00e9\u20ac"), bad = us(u"caf\u263a");
    UNICODE_STRING fallback = us(u"caf_"), dbcsName = us(u"\u30a2x");
    static WCHAR text[] = { 0xe9, 0x20ac, 0 };
    static WCHAR lossy[] = { 0xe9, 0x263a, 0 };
    static WCHAR multi[] = { DBCS_A, 0, 'x', DBCS_A, 0, 0 };
    static WCHAR withNul[] = { 'x', 0, 'y', 0 };
    WCHAR longName[256];
    union { LARGE_INTEGER align; UCHAR bytes[128]; } b;
    KEY_VALUE_FULL_INFORMATION *full = (KEY_VALUE_FULL_INFORMATION *)b.bytes;
    KEY_VALUE_BASIC_INFORMATION *basic = (KEY_VALUE_BASIC_INFORMATION *)b.bytes;
    KEY_VALUE_PARTIAL_INFORMATION *partial = (KEY_VALUE_PARTIAL_INFORMATION *)b.bytes;
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    Value *raw;
    ULONG got, i, dword = 7;
    ULONG basicHeader = FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name);
    long blocks;
    unsigned before;

    win95 = TRUE;
    substituteLoss = TRUE;
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    CHECK(create(&key, KEY_ALL_ACCESS, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    blocks = outstanding;
    CHECK(set(key, &name, 0, REG_SZ, text, sizeof(text)) == STATUS_SUCCESS);
    raw = findValue(at(&machine, "Software\\AnsiTest"), "caf\xe9\x80");
    CHECK(raw && raw->bytes == 3 && !memcmp(raw->data, "\xe9\x80", 3));
    memset(&b, 0, sizeof(b));
    CHECK(query(key, &name, KeyValueFullInformation, b.bytes, sizeof(b), &got) == STATUS_SUCCESS);
    CHECK(full->NameLength == name.Length && !memcmp(full->Name, name.Buffer, name.Length));
    CHECK(full->DataLength == sizeof(text) && full->DataOffset == 32 &&
        !memcmp(b.bytes + 32, text, sizeof(text)));
    CHECK(enumerate(key, 0, KeyValueBasicInformation, b.bytes, sizeof(b), &got) == STATUS_SUCCESS);
    CHECK(basic->NameLength == name.Length && !memcmp(basic->Name, name.Buffer, name.Length));
    CHECK(enumerate(key, 0, KeyValueBasicInformation, b.bytes, basicHeader - 1, &got) == STATUS_BUFFER_TOO_SMALL);
    CHECK(got == basicHeader + name.Length);
    memset(&b, 0xcc, sizeof(b));
    CHECK(enumerate(key, 0, KeyValueBasicInformation, b.bytes, basicHeader + 9, &got) == STATUS_BUFFER_OVERFLOW);
    CHECK(b.bytes[basicHeader + 8] == 0xcc && got == basicHeader + name.Length);
    CHECK(delete(key, &name) == STATUS_SUCCESS);

    /* ASCII names and data need no IFSMgr call. */
    before = encodeCalls + decodeCalls;
    CHECK(set(key, &fallback, 0, REG_DWORD, &dword, sizeof(dword)) == STATUS_SUCCESS);
    CHECK(query(key, &fallback, KeyValueFullInformation, b.bytes, sizeof(b), &got) == STATUS_SUCCESS);
    CHECK(encodeCalls + decodeCalls == before);
    CHECK(set(key, &bad, 0, REG_DWORD, &dword, sizeof(dword)) == STATUS_UNMAPPABLE_CHARACTER);
    CHECK(query(key, &bad, KeyValuePartialInformation, b.bytes, sizeof(b), &got) == STATUS_UNMAPPABLE_CHARACTER);
    CHECK(delete(key, &bad) == STATUS_UNMAPPABLE_CHARACTER);
    CHECK(findValue(at(&machine, "Software\\AnsiTest"), "caf_") != NULL);
    bad = us(withNul);
    bad.Length = 3 * sizeof(WCHAR);
    CHECK(set(key, &bad, 0, REG_SZ, text, sizeof(text)) == STATUS_OBJECT_NAME_INVALID);
    bad.Length = 1;
    CHECK(set(key, &bad, 0, REG_SZ, text, sizeof(text)) == STATUS_OBJECT_NAME_INVALID);
    bad.Length = sizeof(WCHAR);
    bad.Buffer = NULL;
    CHECK(set(key, &bad, 0, REG_SZ, text, sizeof(text)) == STATUS_OBJECT_NAME_INVALID);

    /* String data takes the default character for an unmappable one. */
    CHECK(set(key, &fallback, 0, REG_EXPAND_SZ, lossy, sizeof(lossy)) == STATUS_SUCCESS);
    CHECK(query(key, &fallback, KeyValuePartialInformation, b.bytes, sizeof(b), &got) == STATUS_SUCCESS);
    CHECK(partial->Type == REG_EXPAND_SZ && partial->DataLength == sizeof(lossy) &&
        ((WCHAR *)partial->Data)[0] == 0xe9 && ((WCHAR *)partial->Data)[1] == '_');
    /* Above PASSIVE_LEVEL, and on 98 and Me, data beyond ASCII is refused. */
    WkIrql = DISPATCH_LEVEL;
    CHECK(set(key, &fallback, 0, REG_SZ, text, sizeof(text)) == STATUS_UNMAPPABLE_CHARACTER);
    CHECK(query(key, &fallback, KeyValuePartialInformation, b.bytes, sizeof(b), &got) == STATUS_UNMAPPABLE_CHARACTER);
    WkIrql = PASSIVE_LEVEL;
    win95 = FALSE;
    CHECK(set(key, &name, 0, REG_SZ, text, sizeof(text)) == STATUS_NAME_TOO_LONG);
    CHECK(set(key, &fallback, 0, REG_SZ, text, sizeof(text)) == STATUS_UNMAPPABLE_CHARACTER);
    CHECK(query(key, &fallback, KeyValuePartialInformation, b.bytes, sizeof(b), &got) == STATUS_UNMAPPABLE_CHARACTER);
    win95 = TRUE;
    /* A failed decode of stored data or of a stored name is refused. */
    for (i = 1; i < 256 && keys[i] != at(&machine, "Software\\AnsiTest"); ++i) ;
    CHECK(WkPlatRegSetValue(i, "bad-data", REG_SZ, "\x81", 2) == 0);
    bad = us(u"bad-data");
    failNextDecode = 1;
    CHECK(query(key, &bad, KeyValuePartialInformation, b.bytes, sizeof(b), &got) == STATUS_UNMAPPABLE_CHARACTER);
    CHECK(!failNextDecode);
    CHECK(query(key, &bad, KeyValuePartialInformation, b.bytes, sizeof(b), &got) == STATUS_SUCCESS &&
        ((WCHAR *)partial->Data)[0] == 0x81 && !((WCHAR *)partial->Data)[1]);
    CHECK(WkPlatRegSetValue(i, "bad-data", REG_MULTI_SZ, "\x83\0", 3) == 0);
    failNextDecode = 1;
    CHECK(query(key, &bad, KeyValuePartialInformation, b.bytes, sizeof(b), &got) == STATUS_UNMAPPABLE_CHARACTER);
    failNextDecode = 0;

    /* DBCS data keeps its NUL separators outside the conversion. */
    CHECK(set(key, &dbcsName, 0, REG_MULTI_SZ, multi, sizeof(multi)) == STATUS_SUCCESS);
    raw = findValue(at(&machine, "Software\\AnsiTest"), "\x83\x41x");
    CHECK(raw && raw->bytes == 8 && !memcmp(raw->data, "\x83\x41\0x\x83\x41\0", 8));
    CHECK(query(key, &dbcsName, KeyValueFullInformation, b.bytes, sizeof(b), &got) == STATUS_SUCCESS);
    CHECK(full->NameLength == dbcsName.Length && !memcmp(full->Name, dbcsName.Buffer, dbcsName.Length));
    CHECK(full->DataLength == sizeof(multi) && !memcmp(b.bytes + 24, multi, sizeof(multi)));
    CHECK(delete(key, &dbcsName) == STATUS_SUCCESS);
    for (i = 0; i < 256; ++i) longName[i] = DBCS_A;
    bad.Buffer = longName;
    bad.Length = bad.MaximumLength = sizeof(longName);
    CHECK(set(key, &bad, 0, REG_SZ, text, sizeof(text)) == STATUS_NAME_TOO_LONG);
    bad.Length = 128 * sizeof(WCHAR);
    CHECK(set(key, &bad, 0, REG_SZ, text, sizeof(text)) == STATUS_NAME_TOO_LONG);
    CHECK(outstanding == blocks);
    closeHandle(key);
    substituteLoss = FALSE;
    win95 = FALSE;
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

#include "qrv_8260.h"

static void testTypedRegistry98(void)
{
    QUERYTABLE query = service("RtlQueryRegistryValues");
    WRITEVALUE write = service("RtlWriteRegistryValue");
    const ULONG types[] = { REG_NONE, REG_SZ, REG_DWORD };
    QRV_8260 fixture, before;
    uint32_t major = 19, minor = 10;
    unsigned at;

    win95 = FALSE;
    CHECK(write(RTL_REGISTRY_SERVICES, u"Qrv8260", qrvMajor, REG_DWORD, &major, 4) == STATUS_SUCCESS);
    CHECK(write(RTL_REGISTRY_SERVICES, u"Qrv8260", qrvMinor, REG_DWORD, &minor, 4) == STATUS_SUCCESS);
    for (at = 0; at < sizeof(types) / sizeof(types[0]); ++at) {
        NTSTATUS status;
        qrvInit(&fixture);
        before = fixture;
        if (types[at] == REG_SZ)
            CHECK(write(RTL_REGISTRY_SERVICES, u"Qrv8260", qrvName, REG_SZ, qrvPresent, sizeof(qrvPresent)) == STATUS_SUCCESS);
        else if (types[at] == REG_DWORD)
            CHECK(write(RTL_REGISTRY_SERVICES, u"Qrv8260", qrvName, REG_DWORD, &major, 4) == STATUS_SUCCESS);
        status = query(RTL_REGISTRY_SERVICES, u"Qrv8260", fixture.Table, NULL, NULL);
        qrvCheck(&fixture, &before, types[at], status);
    }
    /* A default of another type than the expected one is applied as given;
     * TYPECHECK checks stored values only. */
    {
        uint32_t fallback = 7;
        CHECK(write(RTL_REGISTRY_SERVICES, u"Qrv8260d", qrvMinor, REG_DWORD, &minor, 4) == STATUS_SUCCESS);
        qrvInit(&fixture);
        fixture.Table[1].DefaultType = 0x01000000 | REG_DWORD;
        fixture.Table[1].DefaultData = &fallback;
        CHECK(query(RTL_REGISTRY_SERVICES, u"Qrv8260d", fixture.Table, NULL, NULL) == STATUS_SUCCESS);
        CHECK(fixture.Major == 7 && fixture.Minor == 10);
    }
    /* A typed entry with a routine and no DIRECT is checked too: a stored
     * value of another type never reaches the routine. */
    {
        RTL_QUERY_REGISTRY_TABLE t[2];
        resetTable(t, 2);
        t[0].QueryRoutine = record;
        t[0].Flags = 0x100;
        t[0].Name = qrvMajor;
        t[0].DefaultType = (ULONG)REG_SZ << 24;
        calls = 0;
        CHECK(query(RTL_REGISTRY_SERVICES, u"Qrv8260", t, NULL, NULL) == (NTSTATUS)0xc0000024L && calls == 0);
        t[0].DefaultType = (ULONG)REG_DWORD << 24;
        CHECK(query(RTL_REGISTRY_SERVICES, u"Qrv8260", t, NULL, NULL) == STATUS_SUCCESS);
        CHECK(calls == 1 && lastType == REG_DWORD && lastLength == 4 && !memcmp(lastData, &major, 4));
    }
}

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
        WCHAR defaultText[5];
        NTSTATUS (*delete)(ULONG, PCWSTR, PCWSTR) = service("RtlDeleteRegistryValue");
        ULONG i;
        CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", u"", REG_SZ, (PVOID)u"keep", sizeof(u"keep")) == STATUS_SUCCESS);
        for (i = 0; i < 0x8000; ++i) longName[i] = 'x';
        longName[0x8000] = 0;
        CHECK(write(RTL_REGISTRY_SERVICES, u"Drv", longName, REG_DWORD, &d, 4) == STATUS_NAME_TOO_LONG);
        CHECK(delete(RTL_REGISTRY_SERVICES, u"Drv", longName) == STATUS_NAME_TOO_LONG);
        resetTable(t, 6);
        s.Buffer = defaultText; s.Length = 0; s.MaximumLength = sizeof(defaultText);
        t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u""; t[0].EntryContext = &s;
        CHECK(query(RTL_REGISTRY_SERVICES, u"Drv", t, NULL, NULL) == STATUS_SUCCESS &&
              s.Length == 8 && !memcmp(s.Buffer, u"keep", 8));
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
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\Drv", FALSE, KEY_ALL_ACCESS, &h) == STATUS_SUCCESS);
    resetTable(t, 6);
    got = 0;
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT; t[0].Name = u"DwordV"; t[0].EntryContext = &got;
    CHECK(query(RTL_REGISTRY_HANDLE, (PCWSTR)h, t, NULL, NULL) == STATUS_SUCCESS && got == 5);
    CHECK(query(RTL_REGISTRY_HANDLE, (PCWSTR)(ULONG_PTR)404, t, NULL, NULL) == STATUS_INVALID_HANDLE);
    closeHandle(h);
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\NewByAnsi", FALSE, KEY_ALL_ACCESS, &h) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\NewByAnsi", TRUE, KEY_ALL_ACCESS, &h) == STATUS_SUCCESS);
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
    buf[0] = '!';
    copyU(&w, NULL);
    CHECK(w.Length == 0 && buf[0] == '!');
    x.Buffer = NULL;
    x.Length = x.MaximumLength = 0;
    copyU(&w, &x);
    CHECK(w.Length == 0 && buf[0] == 0);
    w.MaximumLength = sizeof(buf);
    CHECK(appendZ(&w, u"ab") == STATUS_SUCCESS && w.Length == 4 && buf[2] == 0);
    x = us(u"cd");
    CHECK(appendU(&w, &x) == STATUS_SUCCESS && w.Length == 8 && buf[3] == 'd');
    CHECK(appendZ(&w, u"efghij") == STATUS_BUFFER_TOO_SMALL && w.Length == 8);

    memcpy(buf, u"abc\0!!!!", sizeof(buf));
    w.Length = sizeof(WCHAR);
    CHECK(appendZ(&w, buf) == STATUS_SUCCESS && w.Length == 4 * sizeof(WCHAR));
    CHECK(!memcmp(buf, u"aabc\0!!!", sizeof(buf)));

    memcpy(buf, u"abc\0!!!!", sizeof(buf));
    w.Length = sizeof(WCHAR);
    x = us(buf);
    CHECK(appendU(&w, &x) == STATUS_SUCCESS && w.Length == 4 * sizeof(WCHAR));
    CHECK(!memcmp(buf, u"aabc\0!!!", sizeof(buf)));

    memcpy(buf, u"a!!!!!!!", sizeof(buf));
    w.Length = sizeof(WCHAR);
    x = us(u"");
    CHECK(appendU(&w, &x) == STATUS_SUCCESS && w.Length == sizeof(WCHAR));
    CHECK(!memcmp(buf, u"a!!!!!!!", sizeof(buf)));
    memcpy(buf, u"a!!!!!!!", sizeof(buf));
    CHECK(appendZ(&w, NULL) == STATUS_SUCCESS && w.Length == sizeof(WCHAR));
    CHECK(appendU(&w, NULL) == STATUS_SUCCESS && w.Length == sizeof(WCHAR));
    CHECK(!memcmp(buf, u"a!!!!!!!", sizeof(buf)));

    x = us(u"bc");
    w.MaximumLength = 3 * sizeof(WCHAR) - 1;
    CHECK(appendZ(&w, u"bc") == STATUS_BUFFER_TOO_SMALL && w.Length == sizeof(WCHAR));
    CHECK(!memcmp(buf, u"a!!!!!!!", sizeof(buf)));
    CHECK(appendU(&w, &x) == STATUS_BUFFER_TOO_SMALL && w.Length == sizeof(WCHAR));
    CHECK(!memcmp(buf, u"a!!!!!!!", sizeof(buf)));

    w.MaximumLength = 3 * sizeof(WCHAR);
    CHECK(appendZ(&w, u"bc") == STATUS_SUCCESS && w.Length == w.MaximumLength);
    CHECK(!memcmp(buf, u"abc!!!!!", sizeof(buf)));
    memcpy(buf, u"a!!!!!!!", sizeof(buf));
    w.Length = sizeof(WCHAR);
    CHECK(appendU(&w, &x) == STATUS_SUCCESS && w.Length == w.MaximumLength);
    CHECK(!memcmp(buf, u"abc!!!!!", sizeof(buf)));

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
    /* Every leading character up to a space is skipped, and a prefix is lower
     * case (record 0212, section 2). */
    x = us(u"\r\n 12"); CHECK(u2i(&x, 10, &value) == STATUS_SUCCESS && value == 12);
    x = us(u"0X1F"); CHECK(u2i(&x, 0, &value) == STATUS_SUCCESS && value == 0);
    x = us(u"0O7"); CHECK(u2i(&x, 0, &value) == STATUS_SUCCESS && value == 0);
    x = us(u"0B1"); CHECK(u2i(&x, 0, &value) == STATUS_SUCCESS && value == 0);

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
    CHECK(create(&top, KEY_ALL_ACCESS, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    oa.RootDirectory = top;
    name = us(u"LongName");
    CHECK(create(&sub, KEY_ALL_ACCESS, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    name = us(u"Two");
    CHECK(create(&other, KEY_ALL_ACCESS, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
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
    CHECK(open(&root, KEY_QUERY_VALUE | DELETE, &oa) == STATUS_SUCCESS && query(root, KeyBasicInformation, &b, sizeof(b), &got) == STATUS_SUCCESS &&
          basic->NameLength == 14 && !memcmp(basic->Name, u"MACHINE", 14) && delete(root) == STATUS_CANNOT_DELETE);
    closeHandle(root);
    /* A key with subkeys stays; a deleted key's handles are invalid, all of
     * them, whatever the case of the name they were opened by. */
    CHECK(delete(top) == STATUS_CANNOT_DELETE && at(&machine, "Software\\Query\\Two"));
    name = us(u"\\REGISTRY\\Machine\\software\\query\\LONGNAME");
    CHECK(open(&other, 0, &oa) == STATUS_SUCCESS);
    CHECK(delete(sub) == STATUS_SUCCESS && !at(&machine, "Software\\Query\\LongName"));
    CHECK(query(sub, KeyBasicInformation, &b, sizeof(b), &got) == STATUS_KEY_DELETED && delete(other) == STATUS_KEY_DELETED);
    oa.RootDirectory = sub;
    name = us(u"Below");
    CHECK(create(&root, 0, &oa, 0, NULL, 0, NULL) == STATUS_KEY_DELETED);
    closeHandle(sub);
    closeHandle(other);
    /* Deleted through a name relative to its parent. */
    oa.RootDirectory = top;
    name = us(u"Two");
    CHECK(open(&sub, DELETE, &oa) == STATUS_SUCCESS && delete(sub) == STATUS_SUCCESS && !at(&machine, "Software\\Query\\Two"));
    closeHandle(sub);
    CHECK(delete(top) == STATUS_SUCCESS && at(&machine, "Software") && !at(&machine, "Software\\Query"));
    closeHandle(top);
    CHECK(outstanding == before);
}

static void testKeyAccess(void)
{
    CREATEKEY create = service("ZwCreateKey");
    OPENKEY open = service("ZwOpenKey");
    QUERYVALUE query = service("ZwQueryValueKey");
    SETVALUE set = service("ZwSetValueKey");
    DELVALUE erase = service("ZwDeleteValueKey");
    ENUMKEY enumKey = service("ZwEnumerateKey");
    NTSTATUS (*queryKey)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG) = service("ZwQueryKey");
    ENUMVALUE enumValue = service("ZwEnumerateValueKey");
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    UNICODE_STRING path = us(u"\\Registry\\Machine\\Software\\AccessRights");
    UNICODE_STRING val = us(u"Value"), subkey = us(u"Subkey");
    OBJECT_ATTRIBUTES oa;
    HANDLE writeKey, readKey, noAccess, all, child;
    ULONG data = 123, needed, disposition;
    unsigned beforeCreate;
    PVOID object = NULL;
    const WK_EXPORT *entry;
    NTSTATUS (*reference)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION);
    OBJECT_HANDLE_INFORMATION information = { 0, 0 };
    union { LARGE_INTEGER alignment; UCHAR bytes[128]; } buffer;
    int before = outstanding;

    for (entry = WkObjectExports; strcmp(entry->Name, "ObReferenceObjectByHandle"); ++entry) ;
    reference = entry->Address;
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    CHECK(create(&writeKey, GENERIC_WRITE, &oa, 0, NULL, 0, NULL) == STATUS_SUCCESS);
    CHECK(open(&readKey, GENERIC_READ, &oa) == STATUS_SUCCESS);
    CHECK(open(&noAccess, 0, &oa) == STATUS_SUCCESS);
    beforeCreate = createCalls;
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\AccessRights", TRUE, KEY_READ, &child) == STATUS_SUCCESS);
    CHECK(createCalls == beforeCreate);
    CHECK(reference(child, KEY_SET_VALUE, NULL, UserMode, &object, NULL) == STATUS_INVALID_HANDLE);   /* record 0029, section 3.14 */
    CHECK(reference(child, KEY_QUERY_VALUE, NULL, KernelMode, &object, &information) == STATUS_SUCCESS);
    CHECK(information.GrantedAccess == KEY_READ);
    if (object) WkObjectDereference(object);
    closeHandle(child);
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\AccessRights", FALSE, MAXIMUM_ALLOWED, &all) == STATUS_SUCCESS);
    CHECK(set(writeKey, &val, 0, REG_DWORD, &data, sizeof(data)) == STATUS_SUCCESS);
    CHECK(query(writeKey, &val, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(query(readKey, &val, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(query(noAccess, &val, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(set(readKey, &val, 0, REG_DWORD, &data, sizeof(data)) == STATUS_SUCCESS);
    CHECK(enumValue(writeKey, 0, KeyValueBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(enumValue(readKey, 0, KeyValueBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(queryKey(writeKey, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(queryKey(readKey, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(erase(readKey, &val) == STATUS_SUCCESS);
    CHECK(set(writeKey, &val, 0, REG_DWORD, &data, sizeof(data)) == STATUS_SUCCESS);

    InitializeObjectAttributes(&oa, &subkey, OBJ_CASE_INSENSITIVE, readKey, NULL);
    CHECK(create(&child, KEY_READ, &oa, 0, NULL, 0, &disposition) == STATUS_SUCCESS && disposition == REG_CREATED_NEW_KEY);
    if (child) closeHandle(child);
    CHECK(create(&child, KEY_READ, &oa, 0, NULL, 0, &disposition) == STATUS_SUCCESS && disposition == REG_OPENED_EXISTING_KEY);
    CHECK(enumKey(writeKey, 0, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(enumKey(readKey, 0, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(deleteKey(child) == STATUS_SUCCESS);
    CHECK(erase(all, &val) == STATUS_SUCCESS);
    CHECK(deleteKey(readKey) == STATUS_SUCCESS);
    closeHandle(child);
    {
        PVOID event = WkObjectCreate(sizeof(KEVENT), WK_OBJECT_EVENT, NULL);
        HANDLE wrong = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)event);
        UCHAR kind;
        ULONG_PTR value;
        CHECK(query(wrong, &val, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_INVALID_HANDLE);
        CHECK(set(wrong, &val, 0, REG_DWORD, &data, sizeof(data)) == STATUS_INVALID_HANDLE);
        CHECK(queryKey(wrong, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_INVALID_HANDLE);
        CHECK(deleteKey(wrong) == STATUS_INVALID_HANDLE);
        CHECK(WkHandleRemove(wrong, &kind, &value));
        WkObjectDereference(event);
    }
    closeHandle(all);
    closeHandle(noAccess);
    closeHandle(readKey);
    closeHandle(writeKey);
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
    CHECK(flush(key) == STATUS_KEY_DELETED && flushedKey == 0);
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

typedef NTSTATUS (NTAPI *DEBUG_FILTER_QUERY)(ULONG, ULONG);

static int sameName(const char *a, const char *b) { return !strcmp(a, b); }

static void testDebugFilters(void)
{
    static const UCHAR global[] = { 4, 0, 0, 0 };
    static const UCHAR defaultMask[] = { 0x10, 0, 0, 0 };
    static const UCHAR driver[] = { 8, 2, 0, 0, 0xff };
    static const UCHAR shortMask[] = { 0x20 };
    WK_HKEY key;
    DEBUG_FILTER_QUERY query = (DEBUG_FILTER_QUERY)WkVxdXpDebugLookup("DbgQueryDebugFilterState", sameName);
    CHECK(query != NULL);
    if (!query) return;
    WkVxdInitDebugFilters();
    CHECK(query(WK_DP_WIN2000, 0) == TRUE && query(WK_DP_WIN2000, 2) == FALSE);
    CHECK(query(WK_DP_IHVDRIVER, 3) == FALSE && query(WK_DP_IHVDRIVER, 9) == FALSE);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, WK_DP_KEY, &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WIN2000", REG_DWORD, global, sizeof(global)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "DEFAULT", REG_DWORD, defaultMask, sizeof(defaultMask)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "IHVDRIVER", REG_BINARY, driver, sizeof(driver)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "SYSTEM", REG_DWORD, shortMask, sizeof(shortMask)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCloseKey(key) == WK_ERROR_SUCCESS);
    WkVxdInitDebugFilters();
    CHECK(!openKeys && query(WK_DP_WIN2000, 2) == TRUE && query(WK_DP_WIN2000, 0) == FALSE);
    CHECK(query(WK_DP_IHVDRIVER, 3) == TRUE && query(WK_DP_IHVDRIVER, 9) == TRUE);
    CHECK(query(WK_DP_IHVDRIVER, 4) == FALSE && query(WK_DP_IHVDRIVER, 10) == FALSE);
    CHECK(query(WK_DP_SYSTEM, 5) == TRUE && query(WK_DP_SMSS, 5) == FALSE && query(94, 5) == FALSE);
}

static void testAnsi1252(void)
{
    const char *ansiName = "RtlAnsiStringToUnicodeString";
    WK_HKEY key;
    PVOID address;
    NTSTATUS (*toUnicode)(PUNICODE_STRING, PCANSI_STRING, BOOLEAN);
    NTSTATUS (*toAnsi)(PANSI_STRING, PCUNICODE_STRING, BOOLEAN);
    ULONG (*unicodeSize)(PCANSI_STRING);
    ULONG (*ansiSize)(PCUNICODE_STRING);
    VOID (*freeUnicode)(PUNICODE_STRING) = service("RtlFreeUnicodeString");
    ANSI_STRING a = { 3, 3, "\x80\0\xe9" }, dest;
    WCHAR data[] = { 0x100, 0x2212, 0x4e2d };
    WCHAR wideBuf[] = { '!', '!', '!', '!' };
    UNICODE_STRING u = { 6, 6, data }, wide = { 0, 6, wideBuf };
    char narrowBuf[] = { '!', '!', '!', '!' };
    ULONG baseline = openKeys;
    uint32_t checksum = 2166136261u, i;

    WkVxd95AnsiInit();
    CHECK(WkVxd95AnsiOverride(ansiName, same, &address) && !address);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\Nls\\CodePage", &key) == 0);
    CHECK(!WkVxd95MultiByte);
    CHECK(WkPlatRegSetValue(key, "ACP", 1, "932", 4) == 0);
    WkVxd95AnsiInit();
    CHECK(WkVxd95AnsiOverride(ansiName, same, &address) && !address);
    CHECK(WkVxd95MultiByte);    /* NlsMbCodePageTag (record 0212, section 5) */
    CHECK(WkPlatRegSetValue(key, "ACP", 1, "1252", 5) == 0);
    WkPlatRegCloseKey(key);
    WkVxd95AnsiInit();
    CHECK(!WkVxd95MultiByte);
    CHECK(openKeys == (int)baseline);
    CHECK(WkVxd95AnsiOverride(ansiName, same, &address) && address);
    toUnicode = address;
    CHECK(WkVxd95AnsiOverride("RtlUnicodeStringToAnsiString", same, &address) && address);
    toAnsi = address;
    CHECK(WkVxd95AnsiOverride("RtlxAnsiStringToUnicodeSize", same, &address) && address);
    unicodeSize = address;
    CHECK(WkVxd95AnsiOverride("RtlxUnicodeStringToAnsiSize", same, &address) && address);
    ansiSize = address;
    CHECK(toUnicode && toAnsi && unicodeSize && ansiSize);
    if (!toUnicode || !toAnsi || !unicodeSize || !ansiSize) return;
    CHECK(unicodeSize(&a) == 8 && ansiSize(&u) == 4);
    CHECK(toUnicode(&wide, &a, FALSE) == STATUS_BUFFER_OVERFLOW && wide.Length == 6 && wideBuf[0] == '!');
    wide.MaximumLength = 7;
    CHECK(toUnicode(&wide, &a, FALSE) == STATUS_BUFFER_OVERFLOW && wideBuf[0] == '!');
    CHECK(toUnicode(&wide, &a, TRUE) == STATUS_SUCCESS && wide.Length == 6 && wide.MaximumLength == 8);
    CHECK(wide.Buffer[0] == 0x20ac && wide.Buffer[1] == 0 && wide.Buffer[2] == 0xe9 && wide.Buffer[3] == 0);
    freeUnicode(&wide);
    dest.Buffer = narrowBuf; dest.MaximumLength = 3;
    CHECK(toAnsi(&dest, &u, FALSE) == STATUS_BUFFER_OVERFLOW && dest.Length == 2 && !memcmp(narrowBuf, "A-\0!", 4));
    dest.MaximumLength = 0;
    CHECK(toAnsi(&dest, &u, FALSE) == STATUS_BUFFER_OVERFLOW && dest.Length == 3 && narrowBuf[0] == 'A');
    dest.MaximumLength = sizeof(narrowBuf);
    CHECK(toAnsi(&dest, &u, FALSE) == STATUS_SUCCESS && dest.Length == 3 && !memcmp(narrowBuf, "A-?", 4));
    failAllocation = TRUE;
    CHECK(toUnicode(&wide, &a, TRUE) == STATUS_NO_MEMORY && !wide.Buffer && wide.Length == 6 && wide.MaximumLength == 8);
    CHECK(toAnsi(&dest, &u, TRUE) == STATUS_NO_MEMORY && !dest.Buffer && dest.Length == 3 && dest.MaximumLength == 4);
    failAllocation = FALSE;
    u.Length = 2;
    dest.Buffer = narrowBuf;
    for (i = 0; i <= 0xffff; ++i) {
        data[0] = (WCHAR)i;
        if (toAnsi(&dest, &u, FALSE) != STATUS_SUCCESS) break;
        checksum = (checksum ^ (UCHAR)narrowBuf[0]) * 16777619u;
    }
    CHECK(i == 0x10000 && checksum == 0x75365d8du);
}

static NTSTATUS NTAPI shortCallback(PWSTR name, ULONG type, PVOID data, ULONG length, PVOID context, PVOID entry)
{
    record(name, type, data, length, context, entry);
    return STATUS_BUFFER_TOO_SMALL;
}

static NTSTATUS NTAPI checkEuroName(PWSTR name, ULONG type, PVOID data, ULONG length, PVOID context, PVOID entry)
{
    (void)data; (void)context; (void)entry;
    CHECK(name && name[0] == 'P' && name[5] == 0x20ac && !name[6]);
    CHECK(type == REG_DWORD && length == sizeof(ULONG));
    return STATUS_SUCCESS;
}

/* The handle table is the object manager's: a closed key handle no
 * longer looks up. */
static BOOLEAN keyHandleOpen(HANDLE h)
{
    ULONG_PTR value;
    return WkHandleLookup(h, WK_HANDLE_KEY, &value);
}

static void testInstanceString(void)
{
    static const char terminated[] = "Adapter";
    static const char malformed[] = {'b','a','d'};
    WK_HKEY key;
    WCHAR out[16];
    ULONG bytes = 0;
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\InstanceName", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "FriendlyName", REG_SZ, malformed, sizeof(malformed)) == WK_ERROR_SUCCESS);
    CHECK(WkRegReadInstanceString(key, "FriendlyName", sizeof(out), out, &bytes) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(WkPlatRegSetValue(key, "FriendlyName", REG_BINARY, terminated, sizeof(terminated)) == WK_ERROR_SUCCESS);
    CHECK(WkRegReadInstanceString(key, "FriendlyName", sizeof(out), out, &bytes) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(WkPlatRegSetValue(key, "FriendlyName", REG_SZ, terminated, sizeof(terminated)) == WK_ERROR_SUCCESS);
    CHECK(WkRegReadInstanceString(key, "FriendlyName", 0, out, &bytes) == STATUS_BUFFER_TOO_SMALL);
    CHECK(bytes == sizeof(u"Adapter"));
    CHECK(WkRegReadInstanceString(key, "FriendlyName", sizeof(out), out, &bytes) == STATUS_SUCCESS);
    CHECK(bytes == sizeof(u"Adapter") && !memcmp(out, u"Adapter", bytes));
    WkPlatRegCloseKey(key);
}

static void testRegistry95(void)
{
    QUERYTABLE query = service("RtlQueryRegistryValues");
    WRITEVALUE write = service("RtlWriteRegistryValue");
    NTSTATUS (*remove)(ULONG, PCWSTR, PCWSTR) = service("RtlDeleteRegistryValue");
    NTSTATUS (*check)(ULONG, PCWSTR) = service("RtlCheckRegistryKey");
    NTSTATUS (*create)(ULONG, PCWSTR) = service("RtlCreateRegistryKey");
    OPENKEY open = service("ZwOpenKey");
    RTL_QUERY_REGISTRY_TABLE t[3];
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name = us(u"\\Registry\\Machine\\Software");
    HANDLE key;
    ULONG result = 99, def = 7;
    int baseline = openKeys;

    win95 = TRUE;
    CHECK(create(RTL_REGISTRY_ABSOLUTE, u"\\Registry\\Machine\\Software\\MissingParent\\Child") != STATUS_SUCCESS);
    CHECK(!at(&machine, "Software\\MissingParent"));
    CHECK(create(RTL_REGISTRY_USER, u"Settings") == STATUS_SUCCESS);
    CHECK(at(&currentUser, "Settings") && !at(&users, ".Default\\Settings"));
    CHECK(write(RTL_REGISTRY_USER, u"Settings", u"Choice", REG_DWORD, &def, 4) == STATUS_SUCCESS);
    CHECK(check(RTL_REGISTRY_USER, u"Settings") == STATUS_SUCCESS);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    CHECK(open(&key, 0, &oa) == STATUS_SUCCESS);
    CHECK(check(RTL_REGISTRY_HANDLE, (PCWSTR)key) == STATUS_SUCCESS && !keyHandleOpen(key));

    resetTable(t, 3);
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT | 0x100;
    t[0].Name = u"Choice";
    t[0].EntryContext = &result;
    t[0].DefaultType = REG_SZ << 24;
    CHECK(query(RTL_REGISTRY_USER, u"Settings", t, NULL, NULL) == (NTSTATUS)0xc0000024L && result == 99);
    t[0].DefaultType = REG_DWORD << 24;
    CHECK(query(RTL_REGISTRY_USER, u"Settings", t, NULL, NULL) == STATUS_SUCCESS && result == 7);
    CHECK(remove(RTL_REGISTRY_USER, u"Settings", u"Choice") == STATUS_SUCCESS);
    CHECK(write(RTL_REGISTRY_USER, u"Euro\u20ac", u"Price\u20ac", REG_DWORD, &def, 4) == STATUS_SUCCESS);
    CHECK(at(&currentUser, "Euro\x80"));
    CHECK(check(RTL_REGISTRY_USER, u"Euro\u20ac") == STATUS_SUCCESS);
    t[0].Name = u"Price\u20ac";
    result = 99;
    CHECK(query(RTL_REGISTRY_USER, u"Euro\u20ac", t, NULL, NULL) == STATUS_SUCCESS && result == 7);
    resetTable(t, 3);
    t[0].QueryRoutine = checkEuroName;
    CHECK(query(RTL_REGISTRY_USER, u"Euro\u20ac", t, NULL, NULL) == STATUS_SUCCESS);
    resetTable(t, 3);
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT | 0x100;
    t[0].EntryContext = &result;
    t[0].DefaultType = REG_DWORD << 24;
    CHECK(remove(RTL_REGISTRY_USER, u"Euro\u20ac", u"Price\u20ac") == STATUS_SUCCESS);
    CHECK(write(RTL_REGISTRY_USER, u"Settings", u"Loss\u2603", REG_DWORD, &def, 4) ==
        (NTSTATUS)0xc0000162L);
    t[0].Name = u"Choice";
    t[0].Flags |= RTL_QUERY_REGISTRY_REQUIRED;
    t[0].DefaultType |= REG_DWORD;
    t[0].DefaultData = &def;
    t[0].DefaultLength = 4;
    result = 99;
    CHECK(query(RTL_REGISTRY_USER, u"Settings", t, NULL, NULL) == STATUS_SUCCESS && result == 7);
    CHECK(write(RTL_REGISTRY_USER, u"Settings", u"Command", 2, (PVOID)u"%path%/%missing%", 34) == STATUS_SUCCESS);
    resetTable(t, 3);
    t[0].QueryRoutine = shortCallback;
    t[0].Name = u"Command";
    calls = 0;
    CHECK(query(RTL_REGISTRY_USER, u"Settings", t, NULL, (PVOID)u"PATH=Drive\0") == STATUS_SUCCESS);
    CHECK(calls == 1 && lastType == REG_SZ && wideIs(lastData, "Drive/%missing%"));
    t[0].Flags = RTL_QUERY_REGISTRY_NOEXPAND;
    CHECK(query(RTL_REGISTRY_USER, u"Settings", t, NULL, (PVOID)u"PATH=Drive\0") == STATUS_SUCCESS);
    CHECK(calls == 2 && lastType == 2 && wideIs(lastData, "%path%/%missing%"));
    resetTable(t, 3);
    t[0].Flags = RTL_QUERY_REGISTRY_NOVALUE;
    t[0].QueryRoutine = shortCallback;
    CHECK(query(RTL_REGISTRY_USER, u"Settings", t, NULL, NULL) == STATUS_SUCCESS);
    CHECK(calls == 3 && lastType == 0 && lastNameNull && !lastLength);
    resetTable(t, 3);
    t[0].Flags = RTL_QUERY_REGISTRY_DIRECT;
    CHECK(query(RTL_REGISTRY_USER, u"Settings", t, NULL, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(openKeys == baseline);
    win95 = FALSE;
}

static void testVersion95(void)
{
    const char *path = "Software\\Microsoft\\Windows\\CurrentVersion";
    typedef NTSTATUS (*GET)(WK_XP_VERSION *);
    typedef NTSTATUS (*VERIFY)(const WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
    WK_XP_VERSION_EX actual, required;
    WK_XP_CONDITIONS mask;
    GET get;
    VERIFY verify;
    WK_HKEY key;
    int baseline = openKeys;

    WkVxd95VersionInit();
    CHECK(!WkVxd95VersionLookup("RtlGetVersion", same));
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, path, &key) == 0);
    CHECK(WkPlatRegSetValue(key, "VersionNumber", 1, "4.00.1111", 10) == 0);
    CHECK(WkPlatRegSetValue(key, "SubVersionNumber", 1, " B", 3) == 0);
    WkVxd95VersionInit();
    get = WkVxd95VersionLookup("RtlGetVersion", same);
    verify = WkVxd95VersionLookup("RtlVerifyVersionInfo", same);
    CHECK(get && verify);
    if (get && verify) {
        memset(&actual, 0xff, sizeof(actual));
        actual.Basic.Size = sizeof(actual);
        CHECK(get(&actual.Basic) == STATUS_SUCCESS && actual.Basic.Build == 1111 &&
              actual.Basic.Platform == 1 && actual.Basic.Major == 4 && actual.Basic.Minor == 0);
        CHECK(actual.Basic.Csd[0] == ' ' && actual.Basic.Csd[1] == 'B' && !actual.Basic.Csd[2] &&
              actual.ProductType == 1 && !actual.ServicePackMajor && !actual.SuiteMask && !actual.Reserved);
        required = actual;
        required.Basic.Build = 950;
        mask = WkXpSetCondition(0, 4, 3);
        CHECK(verify(&required, 4, mask) == STATUS_SUCCESS);
        required.Basic.Major = 5;
        mask = WkXpSetCondition(mask, 2, 3);
        CHECK(verify(&required, 6, mask) == (NTSTATUS)0xc0000059L);
        required.Basic.Major = 4;
        required.Basic.Minor = 1;
        mask = WkXpSetCondition(mask, 1, 3);
        CHECK(verify(&required, 7, mask) == (NTSTATUS)0xc0000059L);
        CHECK(verify(&required, 7, 0) == STATUS_INVALID_PARAMETER);
        required.Basic.Minor = actual.Basic.Minor;
        mask = WkXpSetCondition(WkXpSetCondition(0, 2, 1), 1, 2);
        CHECK(verify(&required, 3, mask) == STATUS_SUCCESS);
        required.Basic.Minor = 1;
        mask = WkXpSetCondition(WkXpSetCondition(0, 2, 1), 1, 4);
        CHECK(verify(&required, 3, mask) == (NTSTATUS)0xc0000059L);
    }
    CHECK(WkPlatRegSetValue(key, "VersionNumber", 1, "4.00.invalid", 13) == 0);
    WkPlatRegCloseKey(key);
    WkVxd95VersionInit();
    CHECK(!WkVxd95VersionLookup("RtlGetVersion", same) && !WkVxd95VersionLookup("RtlVerifyVersionInfo", same));
    CHECK(openKeys == baseline);
}

static HANDLE createAt(PCWSTR path, HANDLE parent, ULONG options, NTSTATUS *status)
{
    CREATEKEY create = service("ZwCreateKey");
    UNICODE_STRING name = us(path);
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE, parent, NULL);
    *status = create(&key, KEY_ALL_ACCESS, &oa, 0, NULL, options, NULL);
    return key;
}

static HANDLE openAt(PCWSTR path, HANDLE parent, NTSTATUS *status)
{
    OPENKEY open = service("ZwOpenKey");
    UNICODE_STRING name = us(path);
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE, parent, NULL);
    *status = open(&key, KEY_READ, &oa);
    return key;
}

static void testOverlay(void)
{
    static const WCHAR path[] = u"\\Registry\\Machine\\Software\\Overlay";
    SETVALUE set = service("ZwSetValueKey");
    QUERYVALUE query = service("ZwQueryValueKey");
    DELVALUE erase = service("ZwDeleteValueKey");
    ENUMKEY enumKey = service("ZwEnumerateKey");
    ENUMVALUE enumValue = service("ZwEnumerateValueKey");
    NTSTATUS (*queryKey)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG) = service("ZwQueryKey");
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    const WK_EXPORT *entry;
    NTSTATUS (*reference)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION);
    PVOID object = NULL;
    UNICODE_STRING name = us(u"Message"), lower = us(u"message"), empty = us(u"");
    static const WCHAR message[] = u"\u2603";
    ULONG value = 0x95, needed, i;
    HANDLE key, opened, child, collision, software;
    NTSTATUS status;
    union { LARGE_INTEGER align; UCHAR bytes[256]; } buffer;
    KEY_FULL_INFORMATION *full = (KEY_FULL_INFORMATION *)buffer.bytes;
    KEY_BASIC_INFORMATION *basic = (KEY_BASIC_INFORMATION *)buffer.bytes;
    KEY_VALUE_PARTIAL_INFORMATION *partial = (KEY_VALUE_PARTIAL_INFORMATION *)buffer.bytes;
    unsigned before = nativeWrites, nativeChildren;
    long blocks = outstanding;

    software = openAt(u"\\Registry\\Machine\\Software", NULL, &status);
    CHECK(status == STATUS_SUCCESS && software);
    CHECK(queryKey(software, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    nativeChildren = full->SubKeys;
    key = createAt(path, NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    CHECK(!at(&machine, "Software\\Overlay"));
    CHECK(nativeWrites == before);
    opened = openAt(u"\\registry\\machine\\SOFTWARE\\\\OVERLAY\\", NULL, &status);
    CHECK(status == STATUS_SUCCESS && opened);
    for (entry = WkObjectExports; strcmp(entry->Name, "ObReferenceObjectByHandle"); ++entry) ;
    reference = entry->Address;
    CHECK(reference(opened, KEY_QUERY_VALUE, NULL, KernelMode, &object, NULL) == STATUS_SUCCESS &&
          WkObjectIs(object, WK_OBJECT_KEY));
    if (object) WkObjectDereference(object);

    CHECK(set(key, &name, 0, REG_SZ, (PVOID)message, sizeof(message)) == STATUS_SUCCESS);
    CHECK(set(key, &empty, 0, REG_DWORD, &value, sizeof(value)) == STATUS_SUCCESS);
    CHECK(query(opened, &lower, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          partial->Type == REG_SZ && partial->DataLength == sizeof(message) &&
          !memcmp(partial->Data, message, sizeof(message)));
    CHECK(query(opened, &empty, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          partial->Type == REG_DWORD && partial->DataLength == sizeof(value) &&
          !memcmp(partial->Data, &value, sizeof(value)));
    CHECK(enumValue(key, 0, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(enumValue(key, 1, KeyValueFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(enumValue(key, 2, KeyValueBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_NO_MORE_ENTRIES);
    CHECK(erase(opened, &lower) == STATUS_SUCCESS);
    CHECK(query(key, &name, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_OBJECT_NAME_NOT_FOUND);

    child = createAt(u"Child", opened, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && child);
    collision = createAt(u"Persistent", opened, REG_OPTION_NON_VOLATILE, &status);
    CHECK(status == STATUS_CHILD_MUST_BE_VOLATILE && !collision);
    if (collision) closeHandle(collision);
    collision = createAt(u"Child", opened, REG_OPTION_NON_VOLATILE, &status);
    CHECK(status == STATUS_CHILD_MUST_BE_VOLATILE && !collision);
    if (collision) closeHandle(collision);
    CHECK(queryKey(key, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          full->SubKeys == 1 && full->MaxNameLen == 10 && full->Values == 1 && full->MaxValueDataLen == 4);
    CHECK(enumKey(opened, 0, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          basic->NameLength == 10 && !memcmp(basic->Name, u"Child", 10));
    CHECK(enumKey(key, 0, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          full->SubKeys == 0 && full->Values == 0);
    CHECK(enumKey(key, 1, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_NO_MORE_ENTRIES);
    CHECK(queryKey(software, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          full->SubKeys == nativeChildren + 1);
    for (i = 0; i <= nativeChildren; ++i) {
        if (enumKey(software, i, KeyBasicInformation, &buffer, sizeof(buffer), &needed) != STATUS_SUCCESS) break;
        if (basic->NameLength == 14 && !memcmp(basic->Name, u"Overlay", 14)) break;
    }
    CHECK(i <= nativeChildren);
    CHECK(deleteKey(key) == STATUS_CANNOT_DELETE);
    CHECK(deleteKey(child) == STATUS_SUCCESS);
    CHECK(deleteKey(opened) == STATUS_SUCCESS);
    CHECK(queryKey(key, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_KEY_DELETED);
    closeHandle(child);
    closeHandle(opened);
    closeHandle(key);
    closeHandle(software);
    key = openAt(path, NULL, &status);
    CHECK(status == STATUS_OBJECT_NAME_NOT_FOUND && !key);
    if (key) closeHandle(key);
    CHECK(nativeWrites == before);
    CHECK(outstanding == blocks);
}

static void testOverlayValueLimits(void)
{
    static const WCHAR path[] = u"\\Registry\\Machine\\Software\\OverlayValueLimits";
    /* The pool block holds the header, data, the zero-terminated name and
     * the name's canonical form. */
    struct OverlayValueLayout {
        PVOID Next;
        ULONG Type, Bytes;
        PSTR Name;
        PCWSTR Identity;
        ULONG IdentityChars;
        UCHAR Data[1];
    };
    SETVALUE set = service("ZwSetValueKey");
    ENUMVALUE enumerate = service("ZwEnumerateValueKey");
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    WCHAR text[257];
    UNICODE_STRING name = { 254 * sizeof(WCHAR), sizeof(text), text };
    ULONG data = 95, needed, i;
    NTSTATUS status;
    HANDLE key, native;
    union { LARGE_INTEGER align; UCHAR bytes[544]; } buffer;
    PSTR storedName;

    key = createAt(path, NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    if (!key) return;
    for (i = 0; i < 256; ++i) text[i] = 'x';
    text[256] = 0;

    /* Header, data, the 254-byte name with its terminator, then on a
     * character boundary the name's 254-character canonical form. */
    expectedAllocationSize = ((FIELD_OFFSET(struct OverlayValueLayout, Data) + sizeof(data) + 254 + 2) & ~(SIZE_T)1) +
        254 * sizeof(WCHAR);
    status = set(key, &name, 0, REG_DWORD, &data, sizeof(data));
    expectedAllocationSize = 0;
    CHECK(status == STATUS_SUCCESS && capturedAllocation);
    CHECK(enumerate(key, 0, KeyValueBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    if (capturedAllocation) {
        storedName = (PSTR)capturedAllocation + FIELD_OFFSET(struct OverlayValueLayout, Data) + sizeof(data);
        CHECK(storedName[253] == 'x' && storedName[254] == 0);
        capturedAllocation = NULL;
    }
    name.Length = 255 * sizeof(WCHAR);
    CHECK(set(key, &name, 0, REG_DWORD, &data, sizeof(data)) == STATUS_SUCCESS);
    CHECK(enumerate(key, 1, KeyValueBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          ((KEY_VALUE_BASIC_INFORMATION *)buffer.bytes)->NameLength == 255 * sizeof(WCHAR));
    name.Length = 256 * sizeof(WCHAR);
    CHECK(set(key, &name, 0, REG_DWORD, &data, sizeof(data)) == STATUS_INVALID_PARAMETER);
    native = openAt(u"\\Registry\\Machine\\Software", NULL, &status);
    CHECK(status == STATUS_SUCCESS && native);
    if (native) {
        CHECK(set(native, &name, 0, REG_DWORD, &data, sizeof(data)) == STATUS_NAME_TOO_LONG);
        closeHandle(native);
    }
    CHECK(enumerate(key, 2, KeyValueBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_NO_MORE_ENTRIES);
    CHECK(deleteKey(key) == STATUS_SUCCESS);
    closeHandle(key);
}

/* Extended names in the overlay compare as the registry compares them:
 * decoded and case folded as Unicode, so a Latin-1 letter matches its other
 * case and two double-byte characters whose trail bytes differ in ASCII case
 * stay apart. */
static void testOverlayNames95(void)
{
    static const WCHAR path[] = u"\\Registry\\Machine\\Software\\Caf\u00e9";
    static const WCHAR upper[] = u"\\Registry\\Machine\\Software\\CAF\u00c9";
    static const WCHAR childA[] = { 'X', DBCS_A, 0 }, childTu[] = { 'X', DBCS_TU, 0 };
    static const WCHAR valueA[] = { 'V', DBCS_A, 0 }, valueTu[] = { 'V', DBCS_TU, 0 };
    SETVALUE set = service("ZwSetValueKey");
    QUERYVALUE query = service("ZwQueryValueKey");
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    UNICODE_STRING lowerName = us(u"\u00e9t\u00e9"), upperName = us(u"\u00c9T\u00c9");
    UNICODE_STRING nameA = us(valueA), nameTu = us(valueTu);
    union { LARGE_INTEGER align; UCHAR bytes[128]; } buffer;
    ULONG data = 1, needed;
    NTSTATUS status;
    HANDLE key, opened, child, other;
    long blocks = outstanding;
    win95 = TRUE;
    key = createAt(path, NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    if (!key) { win95 = FALSE; return; }
    opened = openAt(upper, NULL, &status);
    CHECK(status == STATUS_SUCCESS && opened);
    if (opened) closeHandle(opened);
    /* A component matches whole: a longer name is not the key. */
    opened = openAt(u"\\Registry\\Machine\\Software\\CAF\u00c9X", NULL, &status);
    CHECK(status == STATUS_OBJECT_NAME_NOT_FOUND && !opened);
    if (opened) closeHandle(opened);
    child = createAt(childA, key, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && child);
    other = openAt(childTu, key, &status);
    CHECK(status == STATUS_OBJECT_NAME_NOT_FOUND && !other);
    if (other) closeHandle(other);
    CHECK(set(key, &lowerName, 0, REG_DWORD, &data, sizeof(data)) == STATUS_SUCCESS);
    CHECK(query(key, &upperName, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(set(key, &nameA, 0, REG_DWORD, &data, sizeof(data)) == STATUS_SUCCESS);
    CHECK(query(key, &nameTu, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_OBJECT_NAME_NOT_FOUND);
    if (child) {
        CHECK(deleteKey(child) == STATUS_SUCCESS);
        closeHandle(child);
    }
    CHECK(deleteKey(key) == STATUS_SUCCESS);
    closeHandle(key);
    CHECK(outstanding == blocks);
    win95 = FALSE;
}

/* A double-byte name of fewer than 255 characters can encode to the 255
 * bytes the overlay holds: it is stored, enumerated and measured in decoded
 * characters; one byte more is refused. */
static void testOverlayDbcsLimits(void)
{
    static const WCHAR path[] = u"\\Registry\\Machine\\Software\\DbcsLimits";
    SETVALUE set = service("ZwSetValueKey");
    ENUMVALUE enumValue = service("ZwEnumerateValueKey");
    ENUMKEY enumKey = service("ZwEnumerateKey");
    NTSTATUS (*queryKey)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG) = service("ZwQueryKey");
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    WCHAR text[130];
    UNICODE_STRING name = { 0, sizeof(text), text };
    union { LARGE_INTEGER align; UCHAR bytes[600]; } buffer;
    KEY_FULL_INFORMATION *full = (KEY_FULL_INFORMATION *)buffer.bytes;
    ULONG data = 2, needed, i;
    NTSTATUS status;
    HANDLE key, child;
    win95 = TRUE;
    key = createAt(path, NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    if (!key) { win95 = FALSE; return; }
    for (i = 0; i < 127; ++i) text[i] = DBCS_A;
    text[127] = 'x';
    text[128] = 0;
    name.Length = 128 * sizeof(WCHAR);         /* 255 bytes encoded */
    CHECK(set(key, &name, 0, REG_DWORD, &data, sizeof(data)) == STATUS_SUCCESS);
    CHECK(enumValue(key, 0, KeyValueBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          ((KEY_VALUE_BASIC_INFORMATION *)buffer.bytes)->NameLength == 128 * sizeof(WCHAR) &&
          ((KEY_VALUE_BASIC_INFORMATION *)buffer.bytes)->Name[0] == DBCS_A);
    text[127] = DBCS_A;                        /* 256 bytes encoded */
    CHECK(set(key, &name, 0, REG_DWORD, &data, sizeof(data)) == STATUS_INVALID_PARAMETER);
    text[127] = 'x';
    child = createAt(text, key, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && child);
    CHECK(enumKey(key, 0, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          ((KEY_BASIC_INFORMATION *)buffer.bytes)->NameLength == 128 * sizeof(WCHAR));
    CHECK(queryKey(key, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
          full->MaxNameLen == 128 * sizeof(WCHAR) && full->MaxValueNameLen == 128 * sizeof(WCHAR) &&
          full->SubKeys == 1 && full->Values == 1);
    if (child) {
        CHECK(deleteKey(child) == STATUS_SUCCESS);
        closeHandle(child);
    }
    CHECK(deleteKey(key) == STATUS_SUCCESS);
    closeHandle(key);
    win95 = FALSE;
}

/* The volatile-key overlay serves Windows 95, 98 and Me (record 0004,
 * section 3.16): no VMM 4.x registry has volatile keys. */
static void testOverlayGate(void)
{
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    NTSTATUS status;
    HANDLE key;
    unsigned writes = nativeWrites;
    win95 = FALSE;                      /* VMM 4.10 or 4.90: 98 or Me */
    key = createAt(u"\\Registry\\Machine\\Software\\Volatile98", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key && !at(&machine, "Software\\Volatile98") && nativeWrites == writes);
    if (key) {
        CHECK(deleteKey(key) == STATUS_SUCCESS);
        closeHandle(key);
    }
    win95 = TRUE;
    key = createAt(u"\\Registry\\Machine\\Software\\Volatile95", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key && !at(&machine, "Software\\Volatile95"));
    if (key) {
        CHECK(deleteKey(key) == STATUS_SUCCESS);
        closeHandle(key);
    }
    win95 = FALSE;
}

/* Deleting a key marks every handle open on it deleted. The open list is
 * matched under its lock with interrupts disabled, where IFSMgr's decoder
 * must not run (the decoder model checks it), for a native and an overlay
 * key with an extended name and two handles each. */
static void testDeleteExtendedKey(void)
{
    typedef NTSTATUS (*KEY_OPERATION)(HANDLE);
    KEY_OPERATION flush = service("ZwFlushKey"), deleteKey = service("ZwDeleteKey");
    static const WCHAR native[] = u"\\Registry\\Machine\\Software\\D\u00e9l";
    static const WCHAR nativeUpper[] = u"\\Registry\\Machine\\Software\\D\u00c9L";
    static const WCHAR overlay[] = u"\\Registry\\Machine\\Software\\V\u00e9l";
    static const WCHAR overlayUpper[] = u"\\Registry\\Machine\\Software\\V\u00c9L";
    NTSTATUS status;
    HANDLE first, second;
    long blocks = outstanding;
    win95 = TRUE;
    first = createAt(native, NULL, 0, &status);
    CHECK(status == STATUS_SUCCESS && first);
    second = openAt(nativeUpper, NULL, &status);
    CHECK(status == STATUS_SUCCESS && second);
    if (first && second) {
        CHECK(deleteKey(first) == STATUS_SUCCESS && !interruptsOff);
        CHECK(flush(second) == STATUS_KEY_DELETED && !at(&machine, "Software\\D\xe9l"));
    }
    if (first) closeHandle(first);
    if (second) closeHandle(second);
    first = createAt(overlay, NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && first);
    second = openAt(overlayUpper, NULL, &status);
    CHECK(status == STATUS_SUCCESS && second);
    if (first && second) {
        CHECK(deleteKey(first) == STATUS_SUCCESS && !interruptsOff);
        CHECK(flush(second) == STATUS_KEY_DELETED);
    }
    if (first) closeHandle(first);
    if (second) closeHandle(second);
    CHECK(outstanding == blocks);
    win95 = FALSE;
}

/* Two handles to one native key, the second named with the extended
 * component in the other case, in a leaf and then in a middle component.
 * The decoder fails once while the second handle's identity is made; the
 * retry gives the same canonical identity, so deleting through either
 * handle marks the other deleted. A decoder that fails twice refuses the
 * open or create. */
static void testIdentityDecodeFailure(void)
{
    typedef NTSTATUS (*KEY_OPERATION)(HANDLE);
    KEY_OPERATION flush = service("ZwFlushKey"), deleteKey = service("ZwDeleteKey");
    NTSTATUS status;
    HANDLE first, second, parent;
    long blocks = outstanding;
    int which;
    win95 = TRUE;
    for (which = 0; which < 2; ++which) {
        first = createAt(u"\\Registry\\Machine\\Software\\F\u00e9", NULL, 0, &status);
        CHECK(status == STATUS_SUCCESS && first);
        failNextDecode = TRUE;
        failedDecode[0] = 0;
        second = openAt(u"\\Registry\\Machine\\SOFTWARE\\F\u00c9", NULL, &status);
        CHECK(status == STATUS_SUCCESS && second && !failNextDecode && !strcmp(failedDecode, "F\xc9"));
        failNextDecode = FALSE;
        if (first && second) {
            CHECK(deleteKey(which ? second : first) == STATUS_SUCCESS);
            CHECK(flush(which ? first : second) == STATUS_KEY_DELETED);
        }
        if (first) closeHandle(first);
        if (second) closeHandle(second);
    }
    CHECK(!at(&machine, "Software\\F\xe9") && outstanding == blocks);
    /* The same in a middle component. */
    parent = createAt(u"\\Registry\\Machine\\Software\\F\u00e9", NULL, 0, &status);
    CHECK(status == STATUS_SUCCESS && parent);
    for (which = 0; which < 2; ++which) {
        first = createAt(u"\\Registry\\Machine\\Software\\F\u00e9\\Child", NULL, 0, &status);
        CHECK(status == STATUS_SUCCESS && first);
        failNextDecode = TRUE;
        failedDecode[0] = 0;
        second = openAt(u"\\Registry\\Machine\\Software\\F\u00c9\\CHILD", NULL, &status);
        CHECK(status == STATUS_SUCCESS && second && !failNextDecode && !strcmp(failedDecode, "F\xc9"));
        failNextDecode = FALSE;
        if (first && second) {
            CHECK(deleteKey(which ? second : first) == STATUS_SUCCESS);
            CHECK(flush(which ? first : second) == STATUS_KEY_DELETED);
        }
        if (first) closeHandle(first);
        if (second) closeHandle(second);
    }
    /* A decoder that fails twice: no identity, so no key is opened or
     * created and no handle exists. */
    if (parent) {
        unsigned opens = nativeOpens, creates = createCalls;
        failNextDecode = 2;
        first = openAt(u"\\Registry\\Machine\\Software\\F\u00c9", NULL, &status);
        CHECK(status == STATUS_UNMAPPABLE_CHARACTER && !first && !failNextDecode && nativeOpens == opens);
        if (first) closeHandle(first);
        failNextDecode = 2;
        first = createAt(u"\\Registry\\Machine\\Software\\G\u00e9", NULL, 0, &status);
        CHECK(status == STATUS_UNMAPPABLE_CHARACTER && !first && !failNextDecode &&
              createCalls == creates && nativeOpens == opens && !at(&machine, "Software\\G\xe9"));
        if (first) closeHandle(first);
        failNextDecode = 0;
        CHECK(deleteKey(parent) == STATUS_SUCCESS);
        closeHandle(parent);
    }
    CHECK(outstanding == blocks);
    win95 = FALSE;
}

/* An overlay key is found by its canonical identity: a decoder failure
 * after the caller's identity is made changes nothing. An open in the
 * other case finds the volatile key, and a volatile create in the other
 * case opens it instead of adding a second. */
static void testOverlayLookupDecodeFailure(void)
{
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    CREATEKEY create = service("ZwCreateKey");
    UNICODE_STRING name = us(u"\\Registry\\Machine\\Software\\CAF\u00c9");
    OBJECT_ATTRIBUTES attributes;
    NTSTATUS status;
    HANDLE key, opened = NULL, again = NULL;
    ULONG disposition = 0;
    long blocks = outstanding;
    win95 = TRUE;
    key = createAt(u"\\Registry\\Machine\\Software\\Caf\u00e9", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    decodeCalls = 0;
    failDecodeCall = 2;                 /* the first decode after the identity's */
    opened = openAt(u"\\Registry\\Machine\\Software\\CAF\u00c9", NULL, &status);
    CHECK(status == STATUS_SUCCESS && opened && decodeCalls == 1);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    decodeCalls = 0;
    CHECK(create(&again, KEY_ALL_ACCESS, &attributes, 0, NULL, REG_OPTION_VOLATILE, &disposition) == STATUS_SUCCESS &&
          again && disposition == REG_OPENED_EXISTING_KEY && decodeCalls == 1);
    failDecodeCall = 0;
    CHECK(!at(&machine, "Software\\CAF\xc9"));
    if (again) closeHandle(again);
    if (opened) closeHandle(opened);
    if (key) {
        CHECK(deleteKey(key) == STATUS_SUCCESS);
        closeHandle(key);
    }
    CHECK(outstanding == blocks);
    win95 = FALSE;
}

/* 98 and Me: Io's ANSI entry refuses an extended name, whose native
 * equality has no decoder to establish it, before any key is touched; an
 * ASCII name opened in two cases is one key, and deleting through either
 * handle marks the other deleted. */
static void testAnsiNames98(void)
{
    typedef NTSTATUS (*KEY_OPERATION)(HANDLE);
    KEY_OPERATION flush = service("ZwFlushKey"), deleteKey = service("ZwDeleteKey");
    HANDLE first = NULL, second = NULL;
    unsigned opens = nativeOpens, creates = createCalls;
    long blocks = outstanding;
    int which;
    win95 = FALSE;
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\F\xe9", TRUE, KEY_ALL_ACCESS, &first) ==
          STATUS_UNMAPPABLE_CHARACTER && !first);
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\F\xc9", FALSE, KEY_ALL_ACCESS, &second) ==
          STATUS_UNMAPPABLE_CHARACTER && !second);
    CHECK(nativeOpens == opens && createCalls == creates && !at(&machine, "Software\\F\xe9"));
    for (which = 0; which < 2; ++which) {
        first = second = NULL;
        CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\Pair98", TRUE, KEY_ALL_ACCESS, &first) ==
              STATUS_SUCCESS && first);
        CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "SOFTWARE\\PAIR98", FALSE, KEY_ALL_ACCESS, &second) ==
              STATUS_SUCCESS && second);
        if (first && second) {
            CHECK(deleteKey(which ? second : first) == STATUS_SUCCESS);
            CHECK(flush(which ? first : second) == STATUS_KEY_DELETED);
        }
        if (first) closeHandle(first);
        if (second) closeHandle(second);
    }
    CHECK(!at(&machine, "Software\\Pair98") && outstanding == blocks);
}

/* Every site that matches key or value names does so by canonical
 * identity, so a decoder failure never turns a match into a byte
 * comparison: a transient failure is retried, a lasting one fails the
 * call. One case per site. */
static ULONG aliasCount(HANDLE key)
{
    ENUMKEY enumKey = service("ZwEnumerateKey");
    union { LARGE_INTEGER align; UCHAR bytes[600]; } buffer;
    KEY_BASIC_INFORMATION *basic = (KEY_BASIC_INFORMATION *)buffer.bytes;
    ULONG index, needed, count = 0;
    for (index = 0; enumKey(key, index, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS; ++index)
        if (basic->NameLength == 3 * sizeof(WCHAR) && (basic->Name[0] | 0x20) == 's' &&
            (basic->Name[1] | 0x20) == 'h' && (basic->Name[2] == 0xe9 || basic->Name[2] == 0xc9)) ++count;
    return count;
}
static void testNameSitesDecodeFailure(void)
{
    typedef NTSTATUS (*KEY_OPERATION)(HANDLE);
    KEY_OPERATION deleteKey = service("ZwDeleteKey");
    SETVALUE set = service("ZwSetValueKey");
    QUERYVALUE query = service("ZwQueryValueKey");
    ENUMKEY enumKey = service("ZwEnumerateKey");
    NTSTATUS (*queryKey)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG) = service("ZwQueryKey");
    union { LARGE_INTEGER align; UCHAR bytes[600]; } buffer;
    UNICODE_STRING lowerName = us(u"\u00e9t\u00e9"), upperName = us(u"\u00c9T\u00c9");
    NTSTATUS status;
    HANDLE parent, alias, child, software, volatileKey, nativeParent;
    WK_HKEY native;
    ULONG data = 7, needed;
    unsigned writes;
    long blocks = outstanding;
    win95 = TRUE;

    /* isOverlayChild: a native parent opened in the other case still has
     * its volatile child, so it is not deleted. */
    parent = createAt(u"\\Registry\\Machine\\Software\\P\u00e9", NULL, 0, &status);
    CHECK(status == STATUS_SUCCESS && parent);
    child = createAt(u"V", parent, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && child);
    alias = openAt(u"\\Registry\\Machine\\Software\\P\u00c9", NULL, &status);
    CHECK(status == STATUS_SUCCESS && alias);
    if (alias) {
        writes = nativeWrites;
        /* A failure is armed and stays unconsumed: the child is told by
         * stored identities, with no decoder call (before, the comparison
         * decoded and fell back to unequal bytes). */
        failNextDecode = 1;
        CHECK(deleteKey(alias) == STATUS_CANNOT_DELETE && nativeWrites == writes && at(&machine, "Software\\P\xe9"));
        CHECK(failNextDecode == 1);
        failNextDecode = 0;
        closeHandle(alias);
    }
    if (child) {
        CHECK(deleteKey(child) == STATUS_SUCCESS);
        closeHandle(child);
    }
    if (parent) {
        CHECK(deleteKey(parent) == STATUS_SUCCESS);
        closeHandle(parent);
    }

    /* overlayShadowsChild: a native case alias made after the volatile key
     * stays hidden through a transient failure; a lasting one fails the
     * enumeration and the count. */
    volatileKey = createAt(u"\\Registry\\Machine\\Software\\Sh\u00e9", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && volatileKey);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\SH\xc9", &native) == WK_ERROR_SUCCESS);
    WkPlatRegCloseKey(native);
    software = openAt(u"\\Registry\\Machine\\Software", NULL, &status);
    CHECK(status == STATUS_SUCCESS && software);
    if (software) {
        failNextDecode = 1;
        CHECK(aliasCount(software) == 1);
        failNextDecode = 2;
        CHECK(queryKey(software, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_UNMAPPABLE_CHARACTER);
        failNextDecode = 0;
    }
    if (volatileKey) {
        CHECK(deleteKey(volatileKey) == STATUS_SUCCESS);
        closeHandle(volatileKey);
    }
    if (software) {
        CHECK(aliasCount(software) == 1);   /* the native alias, seen again */
        closeHandle(software);
    }
    alias = openAt(u"\\Registry\\Machine\\Software\\SH\u00c9", NULL, &status);
    if (alias) {
        CHECK(deleteKey(alias) == STATUS_SUCCESS);
        closeHandle(alias);
    }

    /* overlayValue: a value name in the other case through a transient
     * failure; a lasting one fails the query. */
    volatileKey = createAt(u"\\Registry\\Machine\\Software\\Values95", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && volatileKey);
    if (volatileKey) {
        CHECK(set(volatileKey, &lowerName, 0, REG_DWORD, &data, sizeof(data)) == STATUS_SUCCESS);
        failNextDecode = 1;
        CHECK(query(volatileKey, &upperName, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
        failNextDecode = 2;
        CHECK(query(volatileKey, &upperName, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) ==
              STATUS_UNMAPPABLE_CHARACTER);
        failNextDecode = 0;
        CHECK(deleteKey(volatileKey) == STATUS_SUCCESS);
        closeHandle(volatileKey);
    }

    /* describeSubkey: the full information of a native subkey builds its
     * identity; a lasting failure fails it. */
    nativeParent = createAt(u"\\Registry\\Machine\\Software\\DsParent", NULL, 0, &status);
    CHECK(status == STATUS_SUCCESS && nativeParent);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\DsParent\\D\xe9", &native) == WK_ERROR_SUCCESS);
    WkPlatRegCloseKey(native);
    if (nativeParent) {
        failNextDecode = 1;
        CHECK(enumKey(nativeParent, 0, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
        failNextDecode = 2;
        CHECK(enumKey(nativeParent, 0, KeyFullInformation, &buffer, sizeof(buffer), &needed) ==
              STATUS_UNMAPPABLE_CHARACTER);
        failNextDecode = 0;
        child = openAt(u"D\u00e9", nativeParent, &status);
        if (child) {
            CHECK(deleteKey(child) == STATUS_SUCCESS);
            closeHandle(child);
        }
        CHECK(deleteKey(nativeParent) == STATUS_SUCCESS);
        closeHandle(nativeParent);
    }
    CHECK(outstanding == blocks);
    win95 = FALSE;
}

/* The overlay's value lookup bounds an ANSI name before folding it; a key's
 * full information measures overlay values from what they store and
 * native names by decoded length, failing a name it cannot decode; a
 * native subkey's identity keeps its whole leaf, and a subkey whose path
 * does not fit is refused, not opened. */
static void testMeasureAndLeaf(void)
{
    typedef NTSTATUS (*KEY_OPERATION)(HANDLE);
    KEY_OPERATION deleteKey = service("ZwDeleteKey");
    SETVALUE set = service("ZwSetValueKey");
    ENUMKEY enumKey = service("ZwEnumerateKey");
    NTSTATUS (*queryKey)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG) = service("ZwQueryKey");
    static const WCHAR dbcsValue[] = { 'V', DBCS_A, 0 };
    UNICODE_STRING latin = us(u"\u00e9t\u00e9"), dbcs = us(dbcsValue);
    union { LARGE_INTEGER align; UCHAR bytes[600]; } buffer;
    KEY_FULL_INFORMATION *full = (KEY_FULL_INFORMATION *)buffer.bytes;
    UCHAR data[12] = { 1 };
    char longName[261], out[8], longPath[600];
    NTSTATUS status;
    HANDLE key = NULL, nativeKey, parent = NULL;
    WK_HKEY native;
    Node *trailParent, *trail;
    ULONG needed, i;
    unsigned opens;
    long blocks = outstanding;
    win95 = TRUE;

    key = createAt(u"\\Registry\\Machine\\Software\\Measure95", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    if (key) {
        /* WkRegReadString: 260 bytes, refused before any decoding. */
        longName[0] = (char)0xe9;
        for (i = 1; i < 260; ++i) longName[i] = 'a';
        longName[260] = 0;
        decodeCalls = 0;
        CHECK(!WkRegReadString(key, longName, out, sizeof(out)) && decodeCalls == 0);
        /* Overlay values measured from their stored forms, no decoding. */
        CHECK(set(key, &latin, 0, REG_BINARY, data, sizeof(data)) == STATUS_SUCCESS);
        CHECK(set(key, &dbcs, 0, REG_BINARY, data, 4) == STATUS_SUCCESS);
        failNextDecode = 2;
        CHECK(queryKey(key, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
              full->Values == 2 && full->MaxValueNameLen == 3 * sizeof(WCHAR) && full->MaxValueDataLen == sizeof(data));
        CHECK(failNextDecode == 2);
        failNextDecode = 0;
        CHECK(deleteKey(key) == STATUS_SUCCESS);
        closeHandle(key);
    }

    /* A native double-byte value name: its decoded length after a transient
     * failure, a failure of the call after a lasting one. */
    nativeKey = createAt(u"\\Registry\\Machine\\Software\\NativeMeasure", NULL, 0, &status);
    CHECK(status == STATUS_SUCCESS && nativeKey);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\NativeMeasure", &native) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(native, "V\x83\x41", REG_BINARY, data, 2) == WK_ERROR_SUCCESS);
    WkPlatRegCloseKey(native);
    if (nativeKey) {
        failNextDecode = 1;
        CHECK(queryKey(nativeKey, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
              full->MaxValueNameLen == 2 * sizeof(WCHAR));
        failNextDecode = 2;
        CHECK(queryKey(nativeKey, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_UNMAPPABLE_CHARACTER);
        failNextDecode = 0;
        CHECK(deleteKey(nativeKey) == STATUS_SUCCESS);
        closeHandle(nativeKey);
    }

    /* A native leaf whose 0x5C byte is a trail byte is folded whole. */
    trailParent = walk(&machine, "Software\\DsTrail", 1);
    trail = calloc(1, sizeof(*trail));
    if (trailParent && trail) {
        strcpy(trail->name, "S\x83\x5c");
        trail->next = trailParent->child;
        trailParent->child = trail;
        parent = openAt(u"\\Registry\\Machine\\Software\\DsTrail", NULL, &status);
        CHECK(status == STATUS_SUCCESS && parent);
        if (parent) {
            lastDecode[0] = 0;
            (void)enumKey(parent, 0, KeyFullInformation, &buffer, sizeof(buffer), &needed);
            CHECK(!strcmp(lastDecode, "S\x83\x5c"));
            closeHandle(parent);
        }
        trailParent->child = trail->next;
    }
    free(trail);

    /* A subkey path past the limit is refused before the native open. */
    strcpy(longPath, "Software\\LongPath");
    for (i = 0; i < 8; ++i) {
        size_t at = strlen(longPath);
        longPath[at] = '\\';
        memset(longPath + at + 1, 'a' + (int)i, 59);
        longPath[at + 60] = 0;
    }
    parent = NULL;
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, longPath, TRUE, KEY_ALL_ACCESS, &parent) == STATUS_SUCCESS && parent);
    strcat(longPath, "\\ChildPastTheLimitOfTheHostedPath");
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, longPath, &native) == WK_ERROR_SUCCESS);
    WkPlatRegCloseKey(native);
    if (parent) {
        opens = nativeOpens;
        CHECK(enumKey(parent, 0, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_NAME_TOO_LONG &&
              nativeOpens == opens);
        CHECK(enumKey(parent, 0, KeyBasicInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
        closeHandle(parent);
    }
    CHECK(outstanding == blocks);
    win95 = FALSE;
}

/* 98 and Me: a native subkey or value with an extended name has no decoded
 * length there, so a key's full information fails instead of reporting its
 * byte count; ASCII names are measured as before. */
static void testMeasure98(void)
{
    typedef NTSTATUS (*KEY_OPERATION)(HANDLE);
    KEY_OPERATION deleteKey = service("ZwDeleteKey");
    NTSTATUS (*queryKey)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG) = service("ZwQueryKey");
    union { LARGE_INTEGER align; UCHAR bytes[600]; } buffer;
    KEY_FULL_INFORMATION *full = (KEY_FULL_INFORMATION *)buffer.bytes;
    UCHAR data[2] = { 0 };
    WK_HKEY native;
    HANDLE subkeys = NULL, values = NULL;
    ULONG needed;
    win95 = FALSE;
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\Measure98Keys\\A\xe9", &native) == WK_ERROR_SUCCESS);
    WkPlatRegCloseKey(native);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\Measure98Values", &native) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(native, "V\x83\x41", REG_BINARY, data, sizeof(data)) == WK_ERROR_SUCCESS);
    WkPlatRegCloseKey(native);
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\Measure98Keys", FALSE, KEY_ALL_ACCESS, &subkeys) ==
          STATUS_SUCCESS && subkeys);
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\Measure98Values", FALSE, KEY_ALL_ACCESS, &values) ==
          STATUS_SUCCESS && values);
    if (subkeys) {
        CHECK(queryKey(subkeys, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_UNMAPPABLE_CHARACTER);
        closeHandle(subkeys);
    }
    if (values) {
        CHECK(queryKey(values, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_UNMAPPABLE_CHARACTER);
        CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\Measure98Values", &native) == WK_ERROR_SUCCESS);
        CHECK(WkPlatRegDeleteValue(native, "V\x83\x41") == WK_ERROR_SUCCESS);
        CHECK(WkPlatRegSetValue(native, "Plain", REG_BINARY, data, sizeof(data)) == WK_ERROR_SUCCESS);
        WkPlatRegCloseKey(native);
        CHECK(queryKey(values, KeyFullInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS &&
              full->Values == 1 && full->MaxValueNameLen == 5 * sizeof(WCHAR));
        CHECK(deleteKey(values) == STATUS_SUCCESS);
        closeHandle(values);
    }
}

/* 98 and Me: Unicode ZwOpenKey and ZwCreateKey refuse an extended key path
 * before any registry access, as the ANSI entry does. */
static void testUnicodeNames98(void)
{
    NTSTATUS status;
    HANDLE key;
    unsigned opens = nativeOpens, creates = createCalls;
    win95 = FALSE;
    key = openAt(u"\\Registry\\Machine\\Software\\F\u00e9", NULL, &status);
    CHECK(status == STATUS_UNMAPPABLE_CHARACTER && !key);
    if (key) closeHandle(key);
    key = createAt(u"\\Registry\\Machine\\Software\\F\u00e9", NULL, 0, &status);
    CHECK(status == STATUS_UNMAPPABLE_CHARACTER && !key);
    if (key) closeHandle(key);
    CHECK(nativeOpens == opens && createCalls == creates && !at(&machine, "Software\\F\xe9"));
}

/* Io's ANSI entry on Windows 95: a 0x5C trail byte inside a double-byte
 * character is not a separator and the path is refused before any key is
 * touched; a double-byte name without one opens. */
static void testAnsiPathSeparators(void)
{
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    HANDLE key = NULL;
    unsigned opens = nativeOpens, creates = createCalls;
    long blocks = outstanding;
    win95 = TRUE;
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\S\x83\x5cX", TRUE, KEY_ALL_ACCESS, &key) ==
          STATUS_UNMAPPABLE_CHARACTER && !key);
    CHECK(nativeOpens == opens && createCalls == creates && !at(&machine, "Software\\S\x83"));
    if (key) closeHandle(key);
    key = NULL;
    CHECK(WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, "Software\\A\x83\x41", TRUE, KEY_ALL_ACCESS, &key) ==
          STATUS_SUCCESS && key && at(&machine, "Software\\A\x83\x41"));
    if (key) {
        CHECK(deleteKey(key) == STATUS_SUCCESS);
        closeHandle(key);
    }
    CHECK(outstanding == blocks);
    win95 = FALSE;
}

/* The overlay on 98 and Me keeps 95's rules: a volatile create at an
 * existing native key collides, and a native key made behind an overlay
 * key is hidden while the overlay key lives and is seen again after. */
static void testOverlay98(void)
{
    typedef NTSTATUS (*KEY_OPERATION)(HANDLE);
    KEY_OPERATION flush = service("ZwFlushKey"), deleteKey = service("ZwDeleteKey");
    NTSTATUS status;
    HANDLE key, opened;
    WK_HKEY native = 0;
    unsigned writes;
    win95 = FALSE;
    if (CHECK_OK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\Native98", &native) == WK_ERROR_SUCCESS))
        WkPlatRegCloseKey(native);
    writes = nativeWrites;
    key = createAt(u"\\Registry\\Machine\\Software\\Native98", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_OBJECT_NAME_COLLISION && !key && nativeWrites == writes);
    if (key) closeHandle(key);

    key = createAt(u"\\Registry\\Machine\\Software\\Shadow98", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key && !at(&machine, "Software\\Shadow98"));
    if (CHECK_OK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\Shadow98", &native) == WK_ERROR_SUCCESS))
        WkPlatRegCloseKey(native);
    opened = openAt(u"\\Registry\\Machine\\Software\\Shadow98", NULL, &status);
    CHECK(status == STATUS_SUCCESS && opened);
    flushedKey = 0;
    if (opened) {
        CHECK(flush(opened) == STATUS_SUCCESS && !flushedKey);    /* the overlay key */
        closeHandle(opened);
    }
    if (key) {
        CHECK(deleteKey(key) == STATUS_SUCCESS);
        closeHandle(key);
    }
    CHECK(at(&machine, "Software\\Shadow98") != NULL);
    opened = openAt(u"\\Registry\\Machine\\Software\\Shadow98", NULL, &status);
    CHECK(status == STATUS_SUCCESS && opened);
    if (opened) {
        CHECK(flush(opened) == STATUS_SUCCESS && flushedKey);     /* the native key */
        closeHandle(opened);
    }
}

/* A name the decoder refuses, in the pinned parent's path and then in the
 * relative name, fails the open before any callback or native open, and
 * gives back its buffer and the parent's pin. */
static unsigned nameCallbacks;
static NTSTATUS NTAPI countNames(PVOID context, PVOID argument, PVOID information)
{
    (void)context; (void)argument; (void)information;
    ++nameCallbacks;
    return STATUS_SUCCESS;
}
static void testRegNameRefused(void)
{
    typedef NTSTATUS (*REGISTER)(WK_REG_CALLBACK, PVOID, PLARGE_INTEGER);
    typedef NTSTATUS (*UNREGISTER)(LARGE_INTEGER);
    REGISTER add = service("CmRegisterCallback");
    UNREGISTER remove = service("CmUnRegisterCallback");
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    LARGE_INTEGER cookie;
    NTSTATUS status;
    HANDLE parent, software, child;
    long blocks = outstanding, before;
    unsigned opens;
    BOOLEAN registered;
    win95 = TRUE;
    parent = createAt(u"\\Registry\\Machine\\Software\\P\u00e9", NULL, 0, &status);
    CHECK(status == STATUS_SUCCESS && parent);
    software = openAt(u"\\Registry\\Machine\\Software", NULL, &status);
    CHECK(status == STATUS_SUCCESS && software);
    cookie.QuadPart = 0;
    status = add(countNames, NULL, &cookie);
    registered = NT_SUCCESS(status);
    CHECK(registered);
    if (parent && software && registered) {
        nameCallbacks = 0;
        opens = nativeOpens;
        before = outstanding;
        failNextDecode = TRUE;
        child = openAt(u"Child", parent, &status);
        CHECK(status == STATUS_UNMAPPABLE_CHARACTER && !child && !failNextDecode &&
              !strcmp(failedDecode, "Software\\P\xe9"));
        CHECK(!nameCallbacks && nativeOpens == opens && outstanding == before);
        if (child) closeHandle(child);
        failNextDecode = TRUE;
        child = openAt(u"\u00e9x", software, &status);
        CHECK(status == STATUS_UNMAPPABLE_CHARACTER && !child && !failNextDecode &&
              !strcmp(failedDecode, "\xe9x"));
        CHECK(!nameCallbacks && nativeOpens == opens && outstanding == before);
        if (child) closeHandle(child);
        failNextDecode = FALSE;
    }
    if (registered) CHECK(remove(cookie) == STATUS_SUCCESS);
    if (software) closeHandle(software);
    if (parent) {
        CHECK(deleteKey(parent) == STATUS_SUCCESS);
        closeHandle(parent);
    }
    CHECK(outstanding == blocks);
    win95 = FALSE;
}

/* Registry callbacks are told the name that was opened, decoded as the open
 * encoded it, for an absolute and a relative open and below an extended
 * parent. */
static WCHAR seenNames[14][96];
static NTSTATUS NTAPI recordNames(PVOID context, PVOID argument, PVOID information)
{
    ULONG kind = (ULONG)(ULONG_PTR)argument, chars;
    PUNICODE_STRING name = NULL;
    (void)context;
    if (kind == 10 || kind == 12) name = ((WK_REG_PRE *)information)->CompleteName;
    else if (kind == 11 || kind == 13) name = ((WK_REG_POST *)information)->CompleteName;
    if (name) {
        chars = name->Length / sizeof(WCHAR);
        if (chars > 95) chars = 95;
        memcpy(seenNames[kind], name->Buffer, chars * sizeof(WCHAR));
        seenNames[kind][chars] = 0;
    }
    return STATUS_SUCCESS;
}
static BOOLEAN sawName(ULONG pre, const WCHAR *expected)
{
    ULONG i;
    for (i = 0; expected[i]; ++i)
        if (seenNames[pre][i] != expected[i] || seenNames[pre + 1][i] != expected[i]) return FALSE;
    return !seenNames[pre][i] && !seenNames[pre + 1][i];
}
static void testCallbackNames95(void)
{
    typedef NTSTATUS (*REGISTER)(WK_REG_CALLBACK, PVOID, PLARGE_INTEGER);
    typedef NTSTATUS (*UNREGISTER)(LARGE_INTEGER);
    REGISTER add = service("CmRegisterCallback");
    UNREGISTER remove = service("CmUnRegisterCallback");
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    static const WCHAR full[] = u"\\Registry\\Machine\\Software\\N\u20ac";
    static const WCHAR below[] = u"\\Registry\\Machine\\Software\\N\u20ac\\Sub";
    LARGE_INTEGER cookie;
    NTSTATUS status;
    HANDLE key, software, relative, sub;
    win95 = TRUE;
    cookie.QuadPart = 0;
    status = add(recordNames, NULL, &cookie);
    CHECK(status == STATUS_SUCCESS);
    if (!NT_SUCCESS(status)) { win95 = FALSE; return; }
    memset(seenNames, 0, sizeof(seenNames));
    key = createAt(full, NULL, 0, &status);
    CHECK(status == STATUS_SUCCESS && key && sawName(10, full));
    software = openAt(u"\\Registry\\Machine\\Software", NULL, &status);
    CHECK(status == STATUS_SUCCESS && software);
    memset(seenNames, 0, sizeof(seenNames));
    relative = openAt(u"N\u20ac", software, &status);
    CHECK(status == STATUS_SUCCESS && relative && sawName(12, full));
    memset(seenNames, 0, sizeof(seenNames));
    sub = createAt(u"Sub", relative, 0, &status);
    CHECK(status == STATUS_SUCCESS && sub && sawName(10, below));
    CHECK(remove(cookie) == STATUS_SUCCESS);
    if (sub) { CHECK(deleteKey(sub) == STATUS_SUCCESS); closeHandle(sub); }
    if (relative) closeHandle(relative);
    if (software) closeHandle(software);
    if (key) { CHECK(deleteKey(key) == STATUS_SUCCESS); closeHandle(key); }
    win95 = FALSE;
}

static void testOverlayPaths(void)
{
    static const WCHAR existing[] = u"\\Registry\\Machine\\Software\\NativeCollision";
    static const WCHAR missing[] = u"\\Registry\\Machine\\AbsentParent\\Descendant";
    SETVALUE set = service("ZwSetValueKey");
    UNICODE_STRING valueName = us(u"Value");
    HANDLE native, key;
    WK_HKEY platformKey;
    NTSTATUS status;
    ULONG options, value = 42;
    unsigned before;

    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\NativeCollision", &platformKey) == WK_ERROR_SUCCESS);
    WkPlatRegCloseKey(platformKey);
    before = nativeWrites;
    key = createAt(existing, NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_OBJECT_NAME_COLLISION && !key);
    if (key) closeHandle(key);
    CHECK(nativeWrites == before);
    native = openAt(existing, NULL, &status);
    CHECK(status == STATUS_SUCCESS && native);
    CHECK(set(native, &valueName, 0, REG_DWORD, &value, sizeof(value)) == STATUS_SUCCESS);
    CHECK(findValue(at(&machine, "Software\\NativeCollision"), "Value") != NULL);
    closeHandle(native);
    before = nativeWrites;
    for (options = REG_OPTION_NON_VOLATILE; options <= REG_OPTION_VOLATILE; ++options) {
        key = createAt(missing, NULL, options, &status);
        CHECK(status == STATUS_OBJECT_NAME_NOT_FOUND && !key);
        if (key) closeHandle(key);
    }
    CHECK(!at(&machine, "AbsentParent"));
    CHECK(nativeWrites == before);
}

static void testOverlayShadow(void)
{
    static const WCHAR path[] = u"\\Registry\\Machine\\Software\\OverlayShadow";
    NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
    HANDLE key, child;
    WK_HKEY native;
    NTSTATUS status;
    unsigned writes;

    key = createAt(path, NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\OverlayShadow\\NativeChild", &native) == WK_ERROR_SUCCESS);
    WkPlatRegCloseKey(native);
    writes = nativeWrites;
    child = openAt(u"NativeChild", key, &status);
    CHECK(status == STATUS_OBJECT_NAME_NOT_FOUND && !child);
    if (child) closeHandle(child);
    CHECK(deleteKey(key) == STATUS_SUCCESS);
    closeHandle(key);
    CHECK(nativeWrites == writes);
    child = openAt(u"\\Registry\\Machine\\Software\\OverlayShadow\\NativeChild", NULL, &status);
    CHECK(status == STATUS_SUCCESS && child);
    if (child) closeHandle(child);
}

static void testKeyLifetime(void)
{
    static const WCHAR path[] = u"\\Registry\\Machine\\Software\\Lifetime";
    SETVALUE set = service("ZwSetValueKey");
    QUERYVALUE query = service("ZwQueryValueKey");
    const WK_EXPORT *entry;
    NTSTATUS (*ref)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION);
    VOID (*deref)(PVOID);
    POBJECT_TYPE eventType;
    UNICODE_STRING name = us(u"Value");
    HANDLE key;
    PVOID object = NULL;
    NTSTATUS status;
    ULONG value = 4, needed;
    unsigned closes, elevated = elevatedCloses;
    long blocks = outstanding;
    union { LARGE_INTEGER align; UCHAR bytes[32]; } buffer;

    key = createAt(path, NULL, REG_OPTION_NON_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    CHECK(set(key, &name, 0, REG_DWORD, &value, sizeof(value)) == STATUS_SUCCESS);
    closeDuringNativeRead = key;
    CHECK(query(key, &name, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(!closeDuringNativeRead);
    CHECK(query(key, &name, KeyValuePartialInformation, &buffer, sizeof(buffer), &needed) == STATUS_INVALID_HANDLE);

    key = openAt(path, NULL, &status);
    CHECK(status == STATUS_SUCCESS && key);
    for (entry = WkObjectExports; strcmp(entry->Name, "ObReferenceObjectByHandle"); ++entry) ;
    ref = entry->Address;
    for (entry = WkObjectExports; strcmp(entry->Name, "ObDereferenceObject"); ++entry) ;
    deref = entry->Address;
    for (entry = WkObjectExports; entry->Name && strcmp(entry->Name, "ExEventObjectType"); ++entry) ;
    eventType = entry->Name ? *(POBJECT_TYPE *)entry->Address : (POBJECT_TYPE)&value;
    CHECK(ref(key, KEY_QUERY_VALUE, eventType, KernelMode, &object, NULL) == STATUS_OBJECT_TYPE_MISMATCH);
    if (object) deref(object);
    object = NULL;
    CHECK(ref(key, KEY_QUERY_VALUE, eventType, UserMode, &object, NULL) == STATUS_INVALID_HANDLE);
    if (object) deref(object);
    object = NULL;
    CHECK(ref(key, KEY_SET_VALUE, NULL, KernelMode, &object, NULL) == STATUS_SUCCESS && object);
    closes = nativeCloses;
    closeHandle(key);
    CHECK(nativeCloses == closes);
    WkIrql = DISPATCH_LEVEL;
    if (object) deref(object);
    CHECK(nativeCloses == closes && elevatedCloses == elevated && deferredClose);
    WkIrql = PASSIVE_LEVEL;
    if (deferredClose) {
        PWORK_QUEUE_ITEM item = deferredClose;
        deferredClose = NULL;
        item->WorkerRoutine(item->Parameter);
    }
    CHECK(nativeCloses == closes + 1 && elevatedCloses == elevated);
    CHECK(outstanding == blocks);
}

static void testOverlayRestart(void)
{
    static const WCHAR path[] = u"\\Registry\\Machine\\Software\\RestartOverlay";
    NTSTATUS status;
    HANDLE key;
    int result, exited;
    /* The first host leaves the key openable and exits without deleting
     * it. Carry any native key on that path to the fresh host's mock hive. */
    pid_t first = fork();
    CHECK(first >= 0);
    if (!first) {
        key = createAt(path, NULL, REG_OPTION_VOLATILE, &status);
        if (!key || status != STATUS_SUCCESS) _exit(1);
        closeHandle(key);
        key = openAt(path, NULL, &status);
        if (!key || status != STATUS_SUCCESS) _exit(1);
        closeHandle(key);
        _exit(at(&machine, "Software\\RestartOverlay") ? 2 : 0);
    }
    if (first < 0) return;
    exited = waitpid(first, &result, 0) == first && WIFEXITED(result);
    CHECK(exited && (WEXITSTATUS(result) == 0 || WEXITSTATUS(result) == 2));
    if (!exited) return;
    if (WEXITSTATUS(result) == 2) walk(&machine, "Software\\RestartOverlay", 1);
    key = openAt(path, NULL, &status);
    CHECK(status == STATUS_OBJECT_NAME_NOT_FOUND && !key);
    if (key) closeHandle(key);
}

static void testRefusedNames(void)
{
    typedef NTSTATUS (*REGISTER)(WK_REG_CALLBACK, PVOID, PLARGE_INTEGER);
    typedef NTSTATUS (*UNREGISTER)(LARGE_INTEGER);
    REGISTER add = service("CmRegisterCallback");
    UNREGISTER remove = service("CmUnRegisterCallback");
    ENUMKEY enumKey = service("ZwEnumerateKey");
    typedef NTSTATUS (*QUERYKEY)(HANDLE, KEY_INFORMATION_CLASS, PVOID, ULONG, PULONG);
    QUERYKEY queryKey = service("ZwQueryKey");
    static WCHAR longName[640], leaf255[256], leaf256[257];
    LARGE_INTEGER cookie;
    NTSTATUS status;
    HANDLE parent, key, volatileParent;
    unsigned before;
    ULONG needed, i;
    UCHAR buffer[1024];
    PKEY_BASIC_INFORMATION basic = (PKEY_BASIC_INFORMATION)buffer;
    KEY_FULL_INFORMATION *full = (KEY_FULL_INFORMATION *)buffer;

    /* A refused relative name gives back the pin on its parent. */
    for (i = 0; i < 639; ++i) longName[i] = 'a';
    CHECK(add(observeRtl, (PVOID)1, &cookie) == STATUS_SUCCESS);
    parent = createAt(u"\\Registry\\Machine\\Software\\PinParent", NULL, 0, &status);
    CHECK(status == STATUS_SUCCESS && parent);
    key = createAt(longName, parent, 0, &status);
    CHECK(status == STATUS_NAME_TOO_LONG && !key);
    key = openAt(longName, parent, &status);
    CHECK(status == STATUS_NAME_TOO_LONG && !key);
    before = nativeCloses;
    closeHandle(parent);
    CHECK(nativeCloses == before + 1);
    CHECK(remove(cookie) == STATUS_SUCCESS);

    /* A component enumeration cannot return is not created. */
    volatileParent = createAt(u"\\Registry\\Machine\\Software\\LongLeaves", NULL, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && volatileParent);
    for (i = 0; i < 255; ++i) leaf255[i] = 'b';
    for (i = 0; i < 256; ++i) leaf256[i] = 'c';
    key = createAt(leaf256, volatileParent, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_NAME_TOO_LONG && !key);
    key = createAt(leaf255, volatileParent, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    if (key) closeHandle(key);
    key = createAt(u"sibling", volatileParent, REG_OPTION_VOLATILE, &status);
    CHECK(status == STATUS_SUCCESS && key);
    if (key) closeHandle(key);
    CHECK(queryKey(volatileParent, KeyFullInformation, buffer, sizeof(buffer), &needed) == STATUS_SUCCESS && full->SubKeys == 2);
    CHECK(enumKey(volatileParent, 0, KeyBasicInformation, buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(enumKey(volatileParent, 1, KeyBasicInformation, buffer, sizeof(buffer), &needed) == STATUS_SUCCESS);
    CHECK(basic->NameLength > 0);
    {
        NTSTATUS (*deleteKey)(HANDLE) = service("ZwDeleteKey");
        HANDLE child = openAt(u"sibling", volatileParent, &status);
        if (child) { CHECK(deleteKey(child) == STATUS_SUCCESS); closeHandle(child); }
        child = openAt(leaf255, volatileParent, &status);
        if (child) { CHECK(deleteKey(child) == STATUS_SUCCESS); closeHandle(child); }
        CHECK(deleteKey(volatileParent) == STATUS_SUCCESS);
    }
    closeHandle(volatileParent);
}

int main(void)
{
    testDebugFilters();
    testUserRoot();
    testUserRootResolve();
    /* Existing system and fixture parents. ZwCreateKey and the RTL
     * wrappers only create the final component of each path. */
    walk(&machine, "System\\CurrentControlSet\\Services", 1);
    walk(&machine, "System\\CurrentControlSet\\Control\\CtlA", 1);
    walk(&machine, "Software\\Microsoft\\Windows NT\\CurrentVersion", 1);
    walk(&machine, "Hardware\\DeviceMap", 1);
    walk(&machine, "System\\CurrentControlSet\\Services\\Class\\USB", 1);
    walk(&users, ".Default", 1);
    testPaths();
    testZw();
    testRegistryAnsi();
    testKeys();
    testKeyAccess();
    testQueryTable();
    testStrings();
    testConversions();
    testAnsi1252();
    testVersion95();
    testRegistry95();
    testTypedRegistry98();
    testInstanceString();
    testCallbacks();
    win95 = TRUE;
    testRefusedNames();
    testOverlay();
    testOverlayValueLimits();
    testOverlayPaths();
    testOverlayShadow();
    testKeyLifetime();
    testOverlayRestart();
    win95 = FALSE;
    testOverlayNames95();
    testOverlayDbcsLimits();
    testOverlayGate();
    testCallbackNames95();
    testDeleteExtendedKey();
    testRegNameRefused();
    testIdentityDecodeFailure();
    testAnsiPathSeparators();
    testOverlayLookupDecodeFailure();
    testAnsiNames98();
    testNameSitesDecodeFailure();
    testUnicodeNames98();
    testMeasureAndLeaf();
    testMeasure98();
    testOverlay98();
    CHECK(outstanding == 0);
    CHECK(openKeys == 0);
    freeTree(&machine);
    freeTree(&users);
    freeTree(&currentUser);
    freeTree(&config);
    if (failures) {
        printf("FAIL: %d of %d registry and string checks failed\n", failures, checks);
        return 1;
    }
    printf("PASS: %d registry and string checks: every RelativeTo mapped, Zw keys and values with short buffers, keys asked and deleted, "
           "RtlQueryRegistryValues direct, routines, defaults, subkeys, deletion and optional keys, "
           "string conversions, no pool block or key left open.\n", checks);
    return 0;
}
