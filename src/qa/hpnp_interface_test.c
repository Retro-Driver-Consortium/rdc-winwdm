/* Exercise the host's interface identity and registry failure paths.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTAPI
#define CONST const
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(status) ((status) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_OBJECT_NAME_EXISTS 1
#define STATUS_OBJECT_NAME_NOT_FOUND (-1)
#define STATUS_ACCESS_DENIED (-2)
#define STATUS_NO_MORE_ENTRIES (-3)
#define STATUS_BUFFER_OVERFLOW (-4)
#define STATUS_BUFFER_TOO_SMALL (-5)
#define STATUS_DATA_ERROR (-6)
#define STATUS_INVALID_DEVICE_REQUEST (-7)
#define STATUS_INSUFFICIENT_RESOURCES (-8)
#define STATUS_INTEGER_OVERFLOW (-9)
#define STATUS_INVALID_PARAMETER (-10)
#define STATUS_INVALID_HANDLE (-11)
#define STATUS_NAME_TOO_LONG (-12)
#define REG_SZ 1
#define REG_BINARY 3
#define REG_DWORD 4
#define KeyBasicInformation 0
#define Executive 0
#define KernelMode 0
#define IO_NO_INCREMENT 0
#define PagedPool 0
#define CHECK(c) do { if (!(c)) { puts(#c); exit(1); } } while (0)

typedef unsigned char BOOLEAN;
typedef unsigned short WCHAR, USHORT;
typedef unsigned long ULONG, *PULONG;
typedef long LONG;
typedef unsigned char UCHAR, *PUCHAR;
typedef void *PVOID;
typedef size_t SIZE_T;
typedef int NTSTATUS;
typedef WCHAR *PWCHAR, *PWSTR;
typedef const WCHAR *PCWSTR;
typedef void *HANDLE, **PHANDLE, *PDEVICE_OBJECT;
typedef struct { USHORT Length, MaximumLength; PWCHAR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { ULONG Data1; USHORT Data2, Data3; unsigned char Data4[8]; } GUID;
typedef struct { unsigned NameLength; WCHAR Name[12]; } KEY_BASIC_INFORMATION;
typedef struct { WCHAR Service[16]; } DRIVER;
typedef struct {
    WCHAR DeviceId[128], Name[48], KeyPath[160];
    PDEVICE_OBJECT Pdo;
    DRIVER *Function;
    BOOLEAN AttachmentKey, Gone, RemoveComplete;
    ULONG Number;
} WH_NODE;

typedef struct {
    int Present, HasEnabled, HasChild;
    ULONG Enabled, IdentityBytes, TargetBytes, ReferenceBytes;
    int ReferenceAt, PropertyAt;
    GUID Category;
    WCHAR Target[160];
    unsigned char Identity[1200];
} ENTRY;
static ENTRY entries[8];
static int valueWrites;
static WH_NODE node;
static ULONG interfaceCount;
static BOOLEAN interfacesInitialized;
static UNICODE_STRING WhHostRegistryPath;
static int root, list, WhInterfaceLock, failOpen, failIdentity, allocations;
/* The WDM 6.00 answer is off here: registration takes its legacy form. */
static int WhApproximate600, WhSystemLevel;
#define WH_LEVEL_600 0x600
static int creates, deletes, notices;
static void WhZero(void *p, size_t bytes) { memset(p, 0, bytes); }
static void WhCopy(void *out, const void *in, size_t bytes) { memcpy(out, in, bytes); }
static void WhLog(const char *format, ...) { (void)format; }
static size_t WhWcsLen(PCWSTR text)
{
    size_t n = 0;
    while (text[n]) ++n;
    return n;
}
static void WhWcsCopy(PWCHAR out, PCWSTR in, SIZE_T capacity)
{
    size_t count = WhWcsLen(in);
    if (count >= capacity) count = capacity - 1;
    WhCopy(out, in, count * sizeof(WCHAR));
    out[count] = 0;
}
static void WhWcsAppend(PWCHAR out, PCWSTR in, SIZE_T capacity)
{
    size_t length = WhWcsLen(out);
    WhWcsCopy(out + length, in, capacity - length);
}
static void WhWcsAppendHex(PWCHAR out, ULONG number, int digits, SIZE_T capacity)
{
    WCHAR text[9];
    int i;
    text[digits] = 0;
    for (i = digits; i; number >>= 4) text[--i] = L"0123456789ABCDEF"[number & 15];
    WhWcsAppend(out, text, capacity);
}
static void WhWcsAppendDec(PWCHAR out, ULONG number, SIZE_T capacity)
{
    WCHAR text[2] = {0, 0};
    CHECK(number < 10);
    text[0] = (WCHAR)(L'0' + number);
    WhWcsAppend(out, text, capacity);
}
static void RtlInitUnicodeString(UNICODE_STRING *out, PCWSTR text)
{
    out->Buffer = (PWCHAR)text;
    out->Length = (USHORT)(WhWcsLen(text) * sizeof(WCHAR));
    out->MaximumLength = out->Length + sizeof(WCHAR);
}
static int RtlEqualUnicodeString(UNICODE_STRING *a, UNICODE_STRING *b, int insensitive)
{
    unsigned i;
    if (a->Length != b->Length) return 0;
    for (i = 0; i < a->Length / sizeof(WCHAR); ++i) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (insensitive && x >= L'a' && x <= L'z') x -= L'a' - L'A';
        if (insensitive && y >= L'a' && y <= L'z') y -= L'a' - L'A';
        if (x != y) return 0;
    }
    return 1;
}
static int equal(PCWSTR a, PCWSTR b)
{
    UNICODE_STRING left, right;
    RtlInitUnicodeString(&left, a);
    RtlInitUnicodeString(&right, b);
    return RtlEqualUnicodeString(&left, &right, FALSE);
}
static SIZE_T RtlCompareMemory(const void *a, const void *b, SIZE_T bytes)
{ return memcmp(a, b, bytes) ? 0 : bytes; }
static NTSTATUS RtlAppendUnicodeStringToString(UNICODE_STRING *out, UNICODE_STRING *in)
{
    if (out->Length + in->Length > out->MaximumLength) return STATUS_BUFFER_TOO_SMALL;
    WhCopy((char *)out->Buffer + out->Length, in->Buffer, in->Length);
    out->Length += in->Length;
    return STATUS_SUCCESS;
}
static void *ExAllocatePool(int pool, size_t bytes)
{
    void *p = malloc(bytes);
    CHECK(pool == PagedPool && p);
    ++allocations;
    return p;
}
static void WhFree(void *p) { if (p) { --allocations; free(p); } }
static int failPoolAllocation;
static void *WhAlloc(int pool, size_t bytes)
{
    if (failPoolAllocation) { --failPoolAllocation; return NULL; }
    return ExAllocatePool(pool, bytes);
}
static LONG WhInterlockedAdd(volatile LONG *value, LONG add) { return *value += add; }
static NTSTATUS WhInterfaceLockAcquire(void)
{
    CHECK(!WhInterfaceLock);
    WhInterfaceLock = 1;
    return STATUS_SUCCESS;
}
static void WhInterfaceLockRelease(void)
{
    CHECK(WhInterfaceLock);
    WhInterfaceLock = 0;
}
/* The stack the action needs: here, or refused as where no thread is made. */
#define WH_INTERFACE_STACK 0x2000
static int stackRuns, refuseStack;
#define __try if (1)
#define __finally if (1)
static NTSTATUS WhRunWithStack(NTSTATUS (*action)(PVOID), PVOID context, ULONG margin)
{
    CHECK(WhInterfaceLock && margin == WH_INTERFACE_STACK);
    ++stackRuns;
    return refuseStack ? STATUS_INSUFFICIENT_RESOURCES : action(context);
}
static WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT device)
{ return device == node.Pdo ? &node : NULL; }
static void WhNodeRelease(WH_NODE *n) { (void)n; }

static NTSTATUS WhOpenKey(PHANDLE out, HANDLE parent, PCWSTR name, BOOLEAN create)
{
    ENTRY *entry;
    CHECK(WhInterfaceLock);
    if (parent == &root && name[0] == L'I' && WhWcsLen(name) > 10) { parent = &list; name += 11; }   /* Interfaces\<n> */
    if (!parent) *out = &root;
    else if (parent == &root) *out = &list;
    else if (parent != &list) {
        entry = parent;
        CHECK(equal(name, L"P") && !create && entry->HasChild);
        *out = &entry->HasChild;
    } else {
        CHECK(parent == &list && name[0] >= L'0' && name[0] - L'0' < (int)(sizeof(entries) / sizeof(entries[0])) && !name[1]);
        entry = entries + name[0] - L'0';
        if (create && failOpen) return STATUS_ACCESS_DENIED;
        if (create) entry->Present = TRUE;
        if (!entry->Present) return STATUS_OBJECT_NAME_NOT_FOUND;
        *out = entry;
    }
    return STATUS_SUCCESS;
}
static void ZwClose(HANDLE key) { CHECK(key); }
static NTSTATUS ZwDeleteKey(HANDLE key)
{
    unsigned i;
    for (i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i)
        if (key == &entries[i].HasChild) {
            entries[i].HasChild = FALSE;
            return STATUS_SUCCESS;
        }
    CHECK(!((ENTRY *)key)->HasChild);
    WhZero(key, sizeof(ENTRY));
    return STATUS_SUCCESS;
}
static NTSTATUS ZwDeleteValueKey(HANDLE key, UNICODE_STRING *name)
{
    ENTRY *entry = key;
    if (equal(name->Buffer, L"Target")) entry->TargetBytes = 0;
    else if (equal(name->Buffer, L"Enabled")) entry->HasEnabled = 0;
    else { CHECK(equal(name->Buffer, L"Identity")); entry->IdentityBytes = 0; }
    return STATUS_SUCCESS;
}
static NTSTATUS ZwEnumerateKey(HANDLE key, ULONG slot, int kind,
                               void *buffer, size_t bytes, PULONG used)
{
    KEY_BASIC_INFORMATION *info = buffer;
    unsigned i;
    CHECK(kind == KeyBasicInformation && bytes >= sizeof(*info));
    if (key != &list) {
        for (i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i)
            if (key == &entries[i] && entries[i].HasChild) {
                CHECK(!slot);
                info->NameLength = sizeof(WCHAR);
                info->Name[0] = L'P';
                *used = sizeof(*info);
                return STATUS_SUCCESS;
            }
        return STATUS_NO_MORE_ENTRIES;
    }
    for (i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i)
        if (entries[i].Present && !slot--) {
            info->NameLength = sizeof(WCHAR);
            info->Name[0] = (WCHAR)(L'0' + i);
            *used = sizeof(*info);
            return STATUS_SUCCESS;
        }
    return STATUS_NO_MORE_ENTRIES;
}
static NTSTATUS WhSetValue(HANDLE key, PCWSTR name, ULONG type, const void *data, ULONG bytes)
{
    ENTRY *entry = key;
    CHECK(WhInterfaceLock && entry->Present);
    if (equal(name, L"Identity")) {
        CHECK(type == REG_BINARY && bytes <= sizeof(entry->Identity));
        if (failIdentity) return STATUS_ACCESS_DENIED;
        WhCopy(entry->Identity, data, bytes);
        entry->IdentityBytes = bytes;
    } else if (equal(name, L"Target")) {
        CHECK(type == REG_SZ && bytes <= sizeof(entry->Target));
        WhCopy(entry->Target, data, bytes);
        entry->TargetBytes = bytes;
    } else if (equal(name, L"CategoryGuid")) {
        CHECK(type == REG_BINARY && bytes == sizeof(GUID));
        WhCopy(&entry->Category, data, bytes);
    } else if (equal(name, L"Reference")) {
        CHECK(type == REG_SZ && bytes >= sizeof(WCHAR) && !((const WCHAR *)data)[bytes / sizeof(WCHAR) - 1]);
        entry->ReferenceBytes = bytes;
        entry->ReferenceAt = ++valueWrites;
    } else if (equal(name, L"PropertyInstance")) {
        entry->PropertyAt = ++valueWrites;
    } else if (equal(name, L"Enabled")) {
        /* A REG_DWORD: four bytes, whatever this compiler's ULONG. */
        CHECK(type == REG_DWORD && (bytes == 4 || bytes == sizeof(ULONG)));
        entry->Enabled = 0;
        WhCopy(&entry->Enabled, data, 4);
        entry->HasEnabled = TRUE;
    }
    return STATUS_SUCCESS;
}
/* Only a disable writes past the stack check: its value is there. */
static int directWrites;
static NTSTATUS ZwSetValueKey(HANDLE key, UNICODE_STRING *name, ULONG title, ULONG type, void *data, ULONG bytes)
{
    ENTRY *entry = key;
    CHECK(equal(name->Buffer, L"Enabled") && !title && entry->HasEnabled && entry->Enabled && !*(ULONG *)data);
    ++directWrites;
    return WhSetValue(key, name->Buffer, type, data, bytes);
}
static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, void *out, PULONG bytes)
{
    ENTRY *entry = key;
    const void *data;
    ULONG size, format;
    if (equal(name, L"Identity")) {
        data = entry->Identity; size = entry->IdentityBytes; format = REG_BINARY;
    } else if (equal(name, L"Target")) {
        data = entry->Target; size = entry->TargetBytes; format = REG_SZ;
    } else if (equal(name, L"CategoryGuid")) {
        data = &entry->Category; size = sizeof(GUID); format = REG_BINARY;
    } else if (equal(name, L"Driver")) {
        data = L"drv"; size = 4 * sizeof(WCHAR); format = REG_SZ;
    } else {
        CHECK(equal(name, L"Enabled"));
        data = &entry->Enabled; size = entry->HasEnabled ? 4 : 0; format = REG_DWORD;
    }
    if (!size) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (size > *bytes) return STATUS_BUFFER_OVERFLOW;
    WhCopy(out, data, size);
    *bytes = size;
    if (type) *type = format;
    return STATUS_SUCCESS;
}
static void IoDeleteSymbolicLink(UNICODE_STRING *name) { CHECK(name->Length); ++deletes; }
static NTSTATUS IoCreateSymbolicLink(UNICODE_STRING *name, UNICODE_STRING *target)
{ CHECK(name->Length && target->Length); ++creates; return STATUS_SUCCESS; }
struct _WK_NOTICE { int Pending; };
static struct _WK_NOTICE arrival;
static struct _WK_NOTICE *WkNoticePrepare(const GUID *category, UNICODE_STRING *name)
{ CHECK(category && name->Length); arrival.Pending = TRUE; return &arrival; }
static BOOLEAN WhNodeStarted(PCWSTR target, PVOID *owner)
{ CHECK(*target); *owner = &node; return TRUE; }
static BOOLEAN WkNoticeArrival(struct _WK_NOTICE *notice, PVOID owner, BOOLEAN started)
{ CHECK(notice == &arrival && owner == &node && started && notice->Pending); notice->Pending = FALSE; return TRUE; }
static BOOLEAN WkNoticeRemoval(UNICODE_STRING *name) { CHECK(name->Length); return TRUE; }
static void WkNoticeDiscard(struct _WK_NOTICE *notice) { CHECK(!notice || notice == &arrival); }
static int guidSame(const GUID *a, const GUID *b)
{ return !memcmp(a, b, sizeof(*a)); }
static void WhNoticesPending(void) { ++notices; }
static ULONG retired = 99, retirements;
static int deletesAtRetire;
static void WhAudioRetire(ULONG number) { CHECK(WhInterfaceLock); retired = number; ++retirements; deletesAtRetire = deletes; }
#define WH_MAX_NAME 32
static BOOLEAN WkNoticeHeld(UNICODE_STRING *name) { CHECK(name->Length); return FALSE; }
static NTSTATUS interfaceAddReg(WH_NODE *n, PCWSTR reference, HANDLE key, BOOLEAN level600)
{ CHECK(n == &node && *reference && key && !level600); return STATUS_SUCCESS; }

#include "hpnp_interface_under_test.h"

int main(void)
{
    GUID category = {1, 2, 3, {0}};
    UNICODE_STRING first, again, reference;
    WCHAR longReference[155];
    unsigned i;
    int beforeDeletes;
    node.Pdo = &node;
    WhWcsCopy(node.Name, L"\\Device\\first", 48);
    WhWcsCopy(node.KeyPath, L"slot", 160);
    WhWcsCopy(node.DeviceId, L"bus\\device", 128);
    refuseStack = 1;
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &first) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!first.Buffer && !interfaceCount && !entries[0].Present && !WhInterfaceLock && stackRuns == 1);
    refuseStack = 0;
    failPoolAllocation = 1;
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &first) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!first.Buffer && !interfaceCount && !WhInterfaceLock);
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &first) == STATUS_SUCCESS && stackRuns == 3);
    entries[0].Enabled = TRUE;
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &again) == STATUS_OBJECT_NAME_EXISTS);
    CHECK(equal(first.Buffer, again.Buffer) && first.Buffer != again.Buffer);
    WhInitInterfaces(&root);
    CHECK(entries[0].Enabled && interfaceCount == 1);
    WhFree(again.Buffer);

    entries[0].Enabled = FALSE;
    stackRuns = 0;
    CHECK(WhIoSetDeviceInterfaceState(&first, TRUE) == STATUS_SUCCESS && stackRuns == 1);
    beforeDeletes = deletes;
    if (WhIoSetDeviceInterfaceState(&first, TRUE) != STATUS_OBJECT_NAME_EXISTS) {
        puts("expect redundant enable to return STATUS_OBJECT_NAME_EXISTS");
        return 1;
    }
    CHECK(deletes == beforeDeletes && creates == 1 && notices == 1);
    retirements = 0;
    directWrites = 0;
    refuseStack = failPoolAllocation = 1;          /* a disable asks for neither; its reads are WhQueryValue's */
    CHECK(WhIoSetDeviceInterfaceState(&first, FALSE) == STATUS_SUCCESS && directWrites == 1);
    CHECK(!entries[0].Enabled && failPoolAllocation == 1);
    refuseStack = failPoolAllocation = 0;
    CHECK(retirements == 1 && !retired);        /* disabled: its pins answer no more */
    CHECK(WhIoSetDeviceInterfaceState(&first, FALSE) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(deletes == beforeDeletes + 1 && creates == 1 && notices == 2);

    CHECK(WhIoSetDeviceInterfaceState(&first, TRUE) == STATUS_SUCCESS);
    beforeDeletes = deletes;
    WhWcsCopy(node.Name, L"\\Device\\moved", 48);
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &again) == STATUS_OBJECT_NAME_EXISTS);
    CHECK(equal(first.Buffer, again.Buffer) && equal(entries[0].Target, node.Name));
    CHECK(!entries[0].Enabled && deletes == beforeDeletes + 1 && notices == 4);
    CHECK(retirements == 2 && !retired);        /* given to another device object */
    CHECK(deletes == deletesAtRetire);          /* once the old one's link is gone */
    WhFree(again.Buffer);

    interfaceCount = 0;
    interfacesInitialized = FALSE;
    WhInitInterfaces(&root);
    CHECK(!entries[0].TargetBytes && !entries[0].HasEnabled && entries[0].IdentityBytes);
    WhWcsCopy(node.Name, L"\\Device\\second", 48);
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &again) == STATUS_OBJECT_NAME_EXISTS);
    CHECK(equal(first.Buffer, again.Buffer) && equal(entries[0].Target, node.Name));
    WhFree(first.Buffer);
    WhFree(again.Buffer);

    RtlInitUnicodeString(&reference, L"audio");
    failOpen = TRUE;
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &again) == STATUS_ACCESS_DENIED);
    CHECK(!again.Buffer && !again.Length && interfaceCount == 1);
    failOpen = FALSE;
    failIdentity = TRUE;
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &again) == STATUS_ACCESS_DENIED);
    CHECK(!again.Buffer && !entries[1].Present && interfaceCount == 1);
    failIdentity = FALSE;
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &first) == STATUS_SUCCESS);
    RtlInitUnicodeString(&reference, L"AUDIO");
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &again) == STATUS_OBJECT_NAME_EXISTS);
    CHECK(equal(first.Buffer, again.Buffer) && interfaceCount == 2);
    WhFree(first.Buffer);
    WhFree(again.Buffer);

    for (i = 0; i < sizeof(longReference) / sizeof(longReference[0]) - 1; ++i) longReference[i] = L'a';
    longReference[i] = 0;
    RtlInitUnicodeString(&reference, longReference);
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &again) == STATUS_BUFFER_TOO_SMALL);
    CHECK(!again.Buffer && !allocations && interfaceCount == 2);

    entries[0].IdentityBytes = 1;
    interfacesInitialized = FALSE;
    WhInitInterfaces(&root);
    CHECK(interfacesInitialized);
    RtlInitUnicodeString(&reference, L"audio");
    if (WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &again) != STATUS_OBJECT_NAME_EXISTS) {
        puts("expect registration after corrupt identity");
        return 1;
    }
    WhFree(again.Buffer);
    entries[0].IdentityBytes = sizeof(entries[0].Identity);
    node.AttachmentKey = TRUE;
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &first) == STATUS_SUCCESS);
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &again) == STATUS_OBJECT_NAME_EXISTS);
    CHECK(equal(first.Buffer, again.Buffer));
    WhFree(first.Buffer);
    WhFree(again.Buffer);
    entries[2].HasChild = TRUE;
    retired = 99;
    WhRetireTransientInterfaces(&node);
    CHECK(!entries[2].Present && interfaceCount == 3);
    CHECK(retired == 2);
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &first) == STATUS_SUCCESS);
    CHECK(equal(first.Buffer, L"\\DosDevices\\WDMIF3"));
    WhFree(first.Buffer);
    entries[3].HasChild = TRUE;
    interfacesInitialized = FALSE;
    WhInitInterfaces(&root);
    CHECK(!entries[3].Present && interfaceCount == 2);
    CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, NULL, &first) == STATUS_SUCCESS);
    CHECK(equal(first.Buffer, L"\\DosDevices\\WDMIF2"));
    WhFree(first.Buffer);
    CHECK(!allocations);
    {
        GUID other = {9, 2, 3, {0}};
        UNICODE_STRING target = {0}, alias = {0};
        node.AttachmentKey = FALSE;
        RtlInitUnicodeString(&reference, L"alias-reference");
        CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &first) == STATUS_SUCCESS);
        WhWcsCopy(node.Name, L"\\Device\\new-name", 48);
        CHECK(WhIoRegisterDeviceInterface(node.Pdo, &other, &reference, &target) == STATUS_SUCCESS);
        /* The persisted device identity is shared even while the stored
         * link targets describe different names. Both links are disabled. */
        CHECK(WhIoGetDeviceInterfaceAlias(&first, &other, &alias) == STATUS_SUCCESS);
        CHECK(equal(alias.Buffer, target.Buffer));
        WhFree(alias.Buffer);
        alias.Buffer = NULL;
        CHECK(WhIoGetDeviceInterfaceAlias(&first, &category, &alias) == STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(!alias.Buffer);
        WhFree(first.Buffer);
        WhFree(target.Buffer);
        CHECK(!allocations);
    }
    {
        /* What a wave filter's levels are saved under: a lasting device's
         * key, or, for one with none, its device ID, which others share. */
        UNICODE_STRING link = {0};
        WCHAR name[200];
        BOOLEAN transient;
        ULONG kept = interfaceCount;
        for (transient = 0; transient < 2; ++transient) {
            node.AttachmentKey = transient;
            RtlInitUnicodeString(&reference, L"wave");
            memset(entries + 7, 0, sizeof(entries[7]));
            interfaceCount = 7;
            CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &link) == STATUS_SUCCESS);
            CHECK(equal(link.Buffer, L"\\DosDevices\\WDMIF7"));
            WhInterfaceLock = 1;                /* as the caller has it */
            CHECK(WhInterfaceLevelName(7, name, 200) == STATUS_OBJECT_NAME_NOT_FOUND);
            WhInterfaceLock = 0;
            CHECK(WhIoSetDeviceInterfaceState(&link, TRUE) == STATUS_SUCCESS);
            WhInterfaceLock = 1;
            CHECK(WhInterfaceLevelName(7, name, 200) == STATUS_SUCCESS);
            CHECK(equal(name, transient ? L"drv#bus#device#wave" : L"drv#slot#wave"));
            CHECK(WhInterfaceLevelName(7, name, 10) == STATUS_NAME_TOO_LONG);
            /* No filter that plays: its reference is another. */
            ((WH_INTERFACE_ID *)entries[7].Identity)->Reference[0] = L'c';
            CHECK(WhInterfaceLevelName(7, name, 200) == STATUS_INVALID_PARAMETER);
            WhInterfaceLock = 0;
            WhFree(link.Buffer);
            CHECK(!allocations);
        }
        memset(entries + 7, 0, sizeof(entries[7]));
        node.AttachmentKey = FALSE;
        interfaceCount = kept;
    }
    {
        /* The longest legacy target registration takes (159 characters and
         * its terminator) can be enabled. */
        WCHAR edge[160];
        UNICODE_STRING link = {0};
        unsigned length = 159 - (unsigned)WhWcsLen(node.Name) - 1;
        for (i = 0; i < length; ++i) edge[i] = L'e';
        edge[length] = 0;
        RtlInitUnicodeString(&reference, edge);
        CHECK(WhIoRegisterDeviceInterface(node.Pdo, &category, &reference, &link) == STATUS_SUCCESS);
        CHECK(WhIoSetDeviceInterfaceState(&link, TRUE) == STATUS_SUCCESS);
        WhFree(link.Buffer);
        CHECK(!allocations);
    }
    {
        /* A persistent registration made with no reference, then the boot
         * reset: listed as inactive from its identity, for its own device
         * (by the key path the identity kept) and no other; a 6.00
         * registration of it then adds the empty Reference first. */
        GUID lonely = {5, 2, 3, {0}};
        UNICODE_STRING link = {0}, again600 = {0};
        PWSTR listed;
        ULONG at, chars, identityBytes;
        CHECK(WhIoRegisterDeviceInterface(node.Pdo, &lonely, NULL, &link) == STATUS_SUCCESS);
        at = interfaceCount - 1;
        CHECK(entries[at].Present && !entries[at].ReferenceBytes && !entries[at].PropertyAt);
        chars = (ULONG)WhWcsLen(link.Buffer);
        interfaceCount = 0;
        interfacesInitialized = FALSE;
        WhInitInterfaces(&root);
        CHECK(!entries[at].TargetBytes && entries[at].IdentityBytes && interfaceCount == at + 1);
        {
            int before = allocations;
            failPoolAllocation = 1;
            CHECK(WhIoGetDeviceInterfaces(&lonely, NULL, 1, &listed) == STATUS_INSUFFICIENT_RESOURCES);
            CHECK(!listed && allocations == before && !failPoolAllocation);
        }
        CHECK(WhIoGetDeviceInterfaces(&lonely, NULL, 1, &listed) == STATUS_SUCCESS);
        CHECK(equal(listed, link.Buffer) && !listed[chars + 1]);
        WhFree(listed);
        CHECK(WhIoGetDeviceInterfaces(&lonely, NULL, 0, &listed) == STATUS_SUCCESS && !listed[0]);
        WhFree(listed);
        CHECK(WhIoGetDeviceInterfaces(&lonely, node.Pdo, 1, &listed) == STATUS_SUCCESS);
        CHECK(equal(listed, link.Buffer) && !listed[chars + 1]);
        WhFree(listed);
        CHECK(WhIoGetDeviceInterfaces(&lonely, node.Pdo, 0, &listed) == STATUS_SUCCESS && !listed[0]);
        WhFree(listed);
        WhWcsCopy(node.KeyPath, L"other-slot", 160);
        CHECK(WhIoGetDeviceInterfaces(&lonely, node.Pdo, 1, &listed) == STATUS_SUCCESS && !listed[0]); /* other-slot */
        WhFree(listed);
        WhWcsCopy(node.KeyPath, L"slot", 160);
        /* Another device at the same PCI location: the key path matches,
         * the device ID does not. */
        WhWcsCopy(node.DeviceId, L"other-device", 128);
        CHECK(WhIoGetDeviceInterfaces(&lonely, node.Pdo, 1, &listed) == STATUS_SUCCESS && !listed[0]); /* other-device */
        WhFree(listed);
        WhWcsCopy(node.DeviceId, L"bus\\device", 128);
        /* A half-made entry (no Identity yet) stays out of the list. */
        identityBytes = entries[at].IdentityBytes;
        entries[at].IdentityBytes = 0;
        CHECK(WhIoGetDeviceInterfaces(&lonely, NULL, 1, &listed) == STATUS_SUCCESS && !listed[0]);
        WhFree(listed);
        entries[at].IdentityBytes = identityBytes;
        WhApproximate600 = 1;
        WhSystemLevel = WH_LEVEL_600;
        CHECK(WhIoRegisterDeviceInterface(node.Pdo, &lonely, NULL, &again600) == STATUS_OBJECT_NAME_EXISTS);
        WhApproximate600 = WhSystemLevel = 0;
        CHECK(equal(again600.Buffer, link.Buffer) && entries[at].ReferenceBytes == sizeof(WCHAR));
        CHECK(entries[at].ReferenceAt && entries[at].ReferenceAt < entries[at].PropertyAt);
        WhFree(link.Buffer);
        WhFree(again600.Buffer);
        CHECK(!allocations);
    }
    puts("hpnp_interface_test: identity, state, malformed keys, transient cleanup and rollback passed");
    return 0;
}
