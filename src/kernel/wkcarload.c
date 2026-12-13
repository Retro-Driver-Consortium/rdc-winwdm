/* The carrier's life cycle (design records 0121, section 3, and 0127, section 4.1): its file, its
 * volatile service key, its load by the system and its unload, for a vendor image the caller maps
 * into it. Built into WKN6.SYS (route C on x64) and the x64 adopted-driver stubs WKS600L.SYS and
 * WKS600U.SYS, each including this file once, after wkcarload.h and with these defined:
 *   WKCAR_PREFIX                 the console prefix of every line, "WKN6: " or "WKS600: "
 *   WKCAR_TEXT(text)             writes text to the caller's console
 *   WKCAR_HEX(text, value)       writes text, then value in eight hexadecimal digits
 *   WKCAR_TAG                    the pool tag
 *   WKCAR_REFERENCE_DRIVER(name, object)  optional: references a driver object by name
 *   WKCAR_LOOKUP_FUNCTION(pc, base)       optional: the system's RtlLookupFunctionEntry
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKCAR_LOOKUP_FUNCTION
#define WKCAR_LOOKUP_FUNCTION(pc, base) ((PVOID)RtlLookupFunctionEntry((pc), (base), NULL))
#define WKCAR_DECLARE_LOOKUP 1
#endif
#ifndef WKCAR_REFERENCE_DRIVER
#define WKCAR_REFERENCE_DRIVER(name, object) ObReferenceObjectByName((name), OBJ_CASE_INSENSITIVE, NULL, 0,     *IoDriverObjectType, KernelMode, NULL, (PVOID *)(object))
#define WKCAR_DECLARE_REFERENCE 1
#endif
#ifdef WKCAR_DECLARE_LOOKUP
/* Exported by the x64 kernels (scripts/imports/systems/w2k3-x64); WDK 7.1 declares it for user mode only. */
NTSYSAPI PVOID NTAPI RtlLookupFunctionEntry(ULONG64 controlPc, PULONG64 imageBase, PVOID historyTable);
#endif
#ifdef WKCAR_DECLARE_REFERENCE
/* Exported by the x64 kernels (scripts/imports/systems/w2k3-x64); declared in no WDK 7.1 kernel header.
 * The form is ReactOS's declaration (sdk/include/ndk/obfuncs.h). */
NTKERNELAPI NTSTATUS ObReferenceObjectByName(PUNICODE_STRING name, ULONG attributes, PACCESS_STATE access,
    ACCESS_MASK desired, POBJECT_TYPE type, KPROCESSOR_MODE mode, PVOID parse, PVOID *object);
extern POBJECT_TYPE *IoDriverObjectType;
#endif

#define CARRIER_NAME_MAX WKCAR_NAME_MAX
#define CARRIER_KEY_MAX WKCAR_KEY_MAX
#define CARRIER_MARK 0x31524143UL          /* "CAR1": the value that marks the key as the carrier's */
static const WCHAR carrierDrivers[] = L"\\SystemRoot\\System32\\Drivers\\";
static const WCHAR carrierObjects[] = L"\\Driver\\";
static const WCHAR carrierSuffix[] = L"_wkc";
static const WCHAR carrierMarkName[] = L"WkN6Carrier";
/* The service the key's carrier serves: two services never share a carrier, whatever their names. */
static const WCHAR carrierServiceName[] = L"WkCarService";
/* The names fit the context's arrays (wkcarload.h). */
typedef char WkCarFileFits[sizeof(((WK_CARRIER *)0)->File) ==
    sizeof(carrierDrivers) + (CARRIER_NAME_MAX + 8) * sizeof(WCHAR) ? 1 : -1];
typedef char WkCarNameFits[sizeof(((WK_CARRIER *)0)->DriverName) ==
    sizeof(carrierObjects) + (CARRIER_NAME_MAX + 8) * sizeof(WCHAR) ? 1 : -1];

/* What one attempt made or took as the carrier's own: only these are rolled back. */
enum { CARRIER_KEY = 1, CARRIER_FILE = 2 };

typedef struct {
    PDRIVER_OBJECT Object;      /* referenced */
    PUCHAR Base;
    ULONG Size;
} CARRIER_MODULE;

static void appendWide(WCHAR *to, ULONG *at, const WCHAR *from, ULONG count)
{
    ULONG i;
    for (i = 0; i < count; ++i) to[(*at)++] = from[i];
    to[*at] = 0;
}

static int carrierPlainChar(WCHAR ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
        ch == '_' || ch == '-' || ch == '.';
}

/* The carrier's name for a service name of count characters, without "_wkc": the name itself when
 * it is at most WKCAR_PLAIN_MAX characters of [A-Za-z0-9_.-] (so the names of every earlier reading
 * stay); otherwise its first WKCAR_HASH_KEEP characters with every other character as '_', then '~'
 * (outside the plain alphabet, so no plain name is ever a hashed one)
 * and the 64-bit FNV-1a of the whole name in 16 hexadecimal digits, each character's 16 bits taken
 * low byte first, A to Z as a to z (registry and object names compare without case). That name is a
 * file name, a key name and an object name for any registry key name. Gives its length, at most
 * WKCAR_NAME_MAX. */
#define WKCAR_PLAIN_MAX WKCAR_NAME_MAX
#define WKCAR_HASH_KEEP 40
static ULONG WkCarName(const WCHAR *name, ULONG count, WCHAR *out)
{
    static const char hex[] = "0123456789abcdef";
    ULONG i, at = 0, high = 0xcbf29ce4UL, low = 0x84222325UL;
    int plain = count <= WKCAR_PLAIN_MAX;

    for (i = 0; i < count && plain; ++i) plain = carrierPlainChar(name[i]);
    if (plain) {
        for (i = 0; i < count; ++i) out[at++] = name[i];
        return at;
    }
    for (i = 0; i < count; ++i) {
        WCHAR ch = name[i] >= 'A' && name[i] <= 'Z' ? (WCHAR)(name[i] + ('a' - 'A')) : name[i];
        unsigned b;
        for (b = 0; b < 2; ++b) {
            /* hash ^= byte; hash *= 0x100000001b3, in two 32-bit halves */
            ULONG l, h;
            low ^= (ULONG)(b ? ch >> 8 : ch) & 0xff;
            l = (low & 0xffff) * 0x1b3;
            h = (low >> 16) * 0x1b3 + (l >> 16);
            high = (high * 0x1b3 + (low << 8) + (h >> 16)) & 0xffffffffUL;
            low = ((h << 16) | (l & 0xffff)) & 0xffffffffUL;
        }
    }
    for (i = 0; i < count && i < WKCAR_HASH_KEEP; ++i) out[at++] = carrierPlainChar(name[i]) ? name[i] : '_';
    out[at++] = '~';
    for (i = 0; i < 8; ++i) out[at++] = hex[(high >> (28 - 4 * i)) & 15];
    for (i = 0; i < 8; ++i) out[at++] = hex[(low >> (28 - 4 * i)) & 15];
    return at;
}
typedef char WkCarHashFits[WKCAR_HASH_KEEP + 17 <= WKCAR_NAME_MAX ? 1 : -1];

/* The names from the last part of the route's registry path: the key beside the route's own. */
static NTSTATUS carrierNames(WK_CARRIER *c, PUNICODE_STRING path)
{
    ULONG n = path->Length / sizeof(WCHAR), start = n, at, length;
    WCHAR name[WKCAR_NAME_MAX];

    if (!path->Buffer) return STATUS_DRIVER_UNABLE_TO_LOAD;
    while (start && path->Buffer[start - 1] != '\\') --start;
    if (start == n || n - start > WKCAR_SERVICE_MAX) return STATUS_DRIVER_UNABLE_TO_LOAD;
    at = 0;
    appendWide(c->Service, &at, path->Buffer + start, n - start);
    length = WkCarName(path->Buffer + start, n - start, name);
    /* The key, "_wkc" and its terminating zero fit. */
    if (start + length + sizeof(carrierSuffix) / sizeof(WCHAR) > CARRIER_KEY_MAX) return STATUS_DRIVER_UNABLE_TO_LOAD;
    at = 0;
    appendWide(c->Key, &at, path->Buffer, start);
    appendWide(c->Key, &at, name, length);
    appendWide(c->Key, &at, carrierSuffix, sizeof(carrierSuffix) / sizeof(WCHAR) - 1);
    at = 0;
    appendWide(c->File, &at, carrierDrivers, sizeof(carrierDrivers) / sizeof(WCHAR) - 1);
    appendWide(c->File, &at, name, length);
    appendWide(c->File, &at, L"_wkc.sys", 8);
    /* The system names a driver it loads from a key after the key's last part. */
    at = 0;
    appendWide(c->DriverName, &at, carrierObjects, sizeof(carrierObjects) / sizeof(WCHAR) - 1);
    appendWide(c->DriverName, &at, name, length);
    appendWide(c->DriverName, &at, carrierSuffix, sizeof(carrierSuffix) / sizeof(WCHAR) - 1);
    return STATUS_SUCCESS;
}

/* The driver object the system made when it loaded the carrier's key, referenced so its image
 * stays mapped while it is used, with that image; none when no driver of the name exists. A
 * lookup that fails otherwise is a failure, not an absence. */
static NTSTATUS carrierFind(WK_CARRIER *c, CARRIER_MODULE *found)
{
    UNICODE_STRING name;
    PDRIVER_OBJECT object = NULL;
    NTSTATUS status;

    found->Object = NULL;
    found->Base = NULL;
    found->Size = 0;
    RtlInitUnicodeString(&name, c->DriverName);
    status = WKCAR_REFERENCE_DRIVER(&name, &object);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND) return STATUS_SUCCESS;
    if (!NT_SUCCESS(status)) return status;
    found->Object = object;
    found->Base = (PUCHAR)object->DriverStart;
    found->Size = object->DriverSize;
    return STATUS_SUCCESS;
}

static void carrierRelease(CARRIER_MODULE *found)
{
    if (found->Object) ObDereferenceObject(found->Object);
    found->Object = NULL;
    found->Base = NULL;
}

static void carrierAttributes(OBJECT_ATTRIBUTES *oa, UNICODE_STRING *name, PCWSTR text)
{
    RtlInitUnicodeString(name, text);
    InitializeObjectAttributes(oa, name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
}

/* Opens the file at the carrier's name with access (and read) and checks, through that same handle,
 * that it is a carrier of this project's (its trailer's code and mark), so no other file can take its
 * place between the check and the write or delete. STATUS_SUCCESS with *out open;
 * STATUS_OBJECT_NAME_NOT_FOUND for no file; STATUS_OBJECT_NAME_COLLISION for another file, never
 * written over or deleted. */
static NTSTATUS carrierOpenOwned(WK_CARRIER *c, ACCESS_MASK access, HANDLE *out)
{
    HANDLE handle = NULL;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    UNICODE_STRING name;
    FILE_STANDARD_INFORMATION info;
    LARGE_INTEGER offset;
    PUCHAR bytes;
    ULONG size;
    NTSTATUS status;

    *out = NULL;
    carrierAttributes(&oa, &name, c->File);
    /* Write-through: a carrier written over is on the disk before the vendor's entry can run. */
    status = ZwCreateFile(&handle, GENERIC_READ | access | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH, NULL, 0);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (!NT_SUCCESS(status)) {
        WKCAR_HEX(WKCAR_PREFIX "carrier file open status=", (ULONG)status);
        WKCAR_TEXT("\n");
        return STATUS_OBJECT_NAME_COLLISION;
    }
    /* The plan refuses a carrier file above WKN6C_FILE_MAX, so every carrier written is read back whole. */
    status = ZwQueryInformationFile(handle, &io, &info, sizeof(info), FileStandardInformation);
    if (!NT_SUCCESS(status) || info.EndOfFile.QuadPart <= 0 || info.EndOfFile.QuadPart > (LONGLONG)WKN6C_FILE_MAX) {
        /* An empty file, or one of another size, is not provably the carrier's: never reclaimed. */
        WKCAR_HEX(WKCAR_PREFIX "carrier file size refused status=", (ULONG)status);
        WKCAR_TEXT("\n");
        ZwClose(handle);
        return STATUS_OBJECT_NAME_COLLISION;
    }
    size = (ULONG)info.EndOfFile.QuadPart;
    bytes = ExAllocatePoolWithTag(PagedPool, size, WKCAR_TAG);
    if (!bytes) {
        ZwClose(handle);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    offset.QuadPart = 0;
    status = ZwReadFile(handle, NULL, NULL, NULL, &io, bytes, size, &offset, NULL);
    if (!NT_SUCCESS(status) || io.Information != size) {
        WKCAR_HEX(WKCAR_PREFIX "carrier file read status=", (ULONG)status);
        WKCAR_TEXT("\n");
        status = STATUS_OBJECT_NAME_COLLISION;
    } else if (WkN6CarrierIsCarrier(bytes, size) != WKN6C_OK) {
        /* A zeroed or other file: not provably the carrier's, never reclaimed. */
        WKCAR_TEXT(WKCAR_PREFIX "carrier file is not a carrier\n");
        status = STATUS_OBJECT_NAME_COLLISION;
    }
    ExFreePool(bytes);
    if (!NT_SUCCESS(status)) {
        ZwClose(handle);
        return status;
    }
    *out = handle;
    return STATUS_SUCCESS;
}

static NTSTATUS carrierDeleteOpen(HANDLE handle)
{
    IO_STATUS_BLOCK io;
    FILE_DISPOSITION_INFORMATION disposition;
    disposition.DeleteFile = TRUE;
    return ZwSetInformationFile(handle, &io, &disposition, sizeof(disposition), FileDispositionInformation);
}

/* Writes the carrier file: made new, or written over a carrier of this project's through the handle
 * that checked it. *owned says whether the file left at the name is this attempt's to roll back. A
 * write that fails deletes the file it was writing. */
static NTSTATUS carrierWriteFile(WK_CARRIER *c, const UCHAR *bytes, ULONG size, int *owned)
{
    HANDLE handle = NULL;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    UNICODE_STRING name;
    LARGE_INTEGER offset;
    FILE_END_OF_FILE_INFORMATION end;
    NTSTATUS status;

    *owned = 0;
    carrierAttributes(&oa, &name, c->File);
    status = ZwCreateFile(&handle, GENERIC_WRITE | DELETE | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, 0,
        FILE_CREATE, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH, NULL, 0);
    if (status == STATUS_OBJECT_NAME_COLLISION) {
        status = carrierOpenOwned(c, GENERIC_WRITE | DELETE, &handle);
        if (!NT_SUCCESS(status)) {
            WKCAR_TEXT(WKCAR_PREFIX "carrier refused: its file name holds another file\n");
            return STATUS_OBJECT_NAME_COLLISION;
        }
    }
    if (!NT_SUCCESS(status)) return status;
    *owned = 1;
    offset.QuadPart = 0;
    status = ZwWriteFile(handle, NULL, NULL, NULL, &io, (PVOID)bytes, size, &offset, NULL);
    if (NT_SUCCESS(status) && io.Information != size) status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (NT_SUCCESS(status)) {
        end.EndOfFile.QuadPart = size;          /* a longer earlier carrier loses its tail */
        status = ZwSetInformationFile(handle, &io, &end, sizeof(end), FileEndOfFileInformation);
    }
    if (!NT_SUCCESS(status) && NT_SUCCESS(carrierDeleteOpen(handle))) *owned = 0;
    ZwClose(handle);
    return status;
}

static NTSTATUS carrierSetValue(HANDLE key, PCWSTR name, ULONG type, const void *data, ULONG bytes)
{
    UNICODE_STRING value;
    RtlInitUnicodeString(&value, name);
    return ZwSetValueKey(key, &value, 0, type, (PVOID)data, bytes);
}

static NTSTATUS carrierSetDword(HANDLE key, PCWSTR name, ULONG value)
{
    UCHAR data[4];
    data[0] = (UCHAR)value;
    data[1] = (UCHAR)(value >> 8);
    data[2] = (UCHAR)(value >> 16);
    data[3] = (UCHAR)(value >> 24);
    return carrierSetValue(key, name, REG_DWORD, data, sizeof(data));
}

static WCHAR lowerWide(WCHAR ch)
{
    return (WCHAR)(ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch);
}

/* Whether an open key holds name as a REG_DWORD of value expected. */
static int carrierKeyDword(HANDLE key, PCWSTR name, ULONG expected)
{
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 4 + sizeof(ULONG) - 1) / sizeof(ULONG) + 1];
    const KEY_VALUE_PARTIAL_INFORMATION *v = (const KEY_VALUE_PARTIAL_INFORMATION *)value;
    const ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    UNICODE_STRING text;
    ULONG returned = 0;

    RtlInitUnicodeString(&text, name);
    return NT_SUCCESS(ZwQueryValueKey(key, &text, KeyValuePartialInformation, value, sizeof(value), &returned)) &&
        returned <= sizeof(value) && returned >= header + 4 && v->Type == REG_DWORD && v->DataLength == 4 &&
        ((ULONG)v->Data[0] | (ULONG)v->Data[1] << 8 | (ULONG)v->Data[2] << 16 | (ULONG)v->Data[3] << 24) == expected;
}

/* Whether an open key is the carrier's: its mark value, written first into a key this route
 * makes, an ImagePath naming the carrier's file, Type 1 (a kernel driver, named under \Driver\)
 * and no ObjectName: the system names the driver a key loads from its Type and ObjectName, so
 * only such a key loads and unloads the driver object this route looks up. A key of another
 * driver has no mark, even one whose ImagePath names a file at the carrier's name. */
static int carrierKeyOwned(WK_CARRIER *c, HANDLE key)
{
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(c->File) + sizeof(ULONG) - 1) / sizeof(ULONG)];
    const KEY_VALUE_PARTIAL_INFORMATION *v = (const KEY_VALUE_PARTIAL_INFORMATION *)value;
    const ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    UNICODE_STRING name;
    ULONG returned = 0, n, i;
    const WCHAR *text;

    if (!carrierKeyDword(key, carrierMarkName, CARRIER_MARK) || !carrierKeyDword(key, L"Type", 1)) return 0;
    RtlInitUnicodeString(&name, L"ObjectName");
    returned = 0;
    if (ZwQueryValueKey(key, &name, KeyValuePartialInformation, value, sizeof(value), &returned) !=
        STATUS_OBJECT_NAME_NOT_FOUND) return 0;
    RtlInitUnicodeString(&name, L"ImagePath");
    returned = 0;
    if (!NT_SUCCESS(ZwQueryValueKey(key, &name, KeyValuePartialInformation, value, sizeof(value), &returned)) ||
        returned > sizeof(value) || returned < header || (v->Type != REG_EXPAND_SZ && v->Type != REG_SZ) ||
        v->DataLength % sizeof(WCHAR) || v->DataLength > returned - header) return 0;
    text = (const WCHAR *)v->Data;
    n = v->DataLength / sizeof(WCHAR);
    if (n && !text[n - 1]) --n;
    for (i = 0; i < n && c->File[i]; ++i)
        if (lowerWide(text[i]) != lowerWide(c->File[i])) return 0;
    if (i != n || c->File[i]) return 0;
    /* The service it serves: this route's own (registry names compare without case). */
    {
        ULONG owner[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(c->Service) + sizeof(ULONG) - 1) / sizeof(ULONG)];
        const KEY_VALUE_PARTIAL_INFORMATION *o = (const KEY_VALUE_PARTIAL_INFORMATION *)owner;
        RtlInitUnicodeString(&name, carrierServiceName);
        returned = 0;
        if (!NT_SUCCESS(ZwQueryValueKey(key, &name, KeyValuePartialInformation, owner, sizeof(owner), &returned)) ||
            returned > sizeof(owner) || returned < header || o->Type != REG_SZ ||
            o->DataLength % sizeof(WCHAR) || o->DataLength > returned - header) return 0;
        text = (const WCHAR *)o->Data;
        n = o->DataLength / sizeof(WCHAR);
        if (n && !text[n - 1]) --n;
        for (i = 0; i < n && c->Service[i]; ++i)
            if (lowerWide(text[i]) != lowerWide(c->Service[i])) return 0;
        return i == n && !c->Service[i];
    }
}

/* Whether the key at the carrier's name exists and is the carrier's. */
static int carrierKeyIsOwn(WK_CARRIER *c)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    int own = 0;

    carrierAttributes(&oa, &name, c->Key);
    if (NT_SUCCESS(ZwOpenKey(&key, DELETE | KEY_QUERY_VALUE, &oa))) {
        own = carrierKeyOwned(c, key);
        ZwClose(key);
    }
    return own;
}

/* A volatile key: gone at the next start of the system with the load it served. A key that
 * already exists is taken only if it is the carrier's own. *owned says whether the key left
 * at the name is this attempt's to roll back. */
static NTSTATUS carrierWriteKey(WK_CARRIER *c, int *owned)
{
    HANDLE key = NULL;
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    ULONG disposition = 0, bytes = 0;
    NTSTATUS status;

    *owned = 0;
    carrierAttributes(&oa, &name, c->Key);
    status = ZwCreateKey(&key, KEY_ALL_ACCESS, &oa, 0, NULL, REG_OPTION_VOLATILE, &disposition);
    if (!NT_SUCCESS(status)) return status;
    if (disposition != REG_CREATED_NEW_KEY && !carrierKeyOwned(c, key)) {
        ZwClose(key);
        WKCAR_TEXT(WKCAR_PREFIX "carrier refused: its service key belongs to another driver\n");
        return STATUS_OBJECT_NAME_COLLISION;
    }
    *owned = 1;
    while (c->File[bytes / sizeof(WCHAR)]) bytes += sizeof(WCHAR);
    /* The mark first: it is what makes the key the carrier's. Then the image, a kernel driver
     * started on demand, with normal error control. A key this call made and could not fill
     * goes again. */
    status = carrierSetDword(key, carrierMarkName, CARRIER_MARK);
    if (NT_SUCCESS(status)) status = carrierSetValue(key, L"ImagePath", REG_EXPAND_SZ, c->File, bytes + sizeof(WCHAR));
    if (NT_SUCCESS(status)) status = carrierSetDword(key, L"Type", 1);
    if (NT_SUCCESS(status)) status = carrierSetDword(key, L"Start", 3);
    if (NT_SUCCESS(status)) status = carrierSetDword(key, L"ErrorControl", 1);
    if (NT_SUCCESS(status)) {
        ULONG serviceBytes = 0;
        while (c->Service[serviceBytes / sizeof(WCHAR)]) serviceBytes += sizeof(WCHAR);
        status = carrierSetValue(key, carrierServiceName, REG_SZ, c->Service, serviceBytes + sizeof(WCHAR));
    }
    if (!NT_SUCCESS(status) && disposition == REG_CREATED_NEW_KEY && NT_SUCCESS(ZwDeleteKey(key))) *owned = 0;
    ZwClose(key);
    return status;
}

/* Removes the carrier's key and file that what names, each only if it is the carrier's own. */
static void carrierRemove(WK_CARRIER *c, unsigned what)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    HANDLE handle = NULL;
    NTSTATUS status;

    if (what & CARRIER_KEY) {
        carrierAttributes(&oa, &name, c->Key);
        if (NT_SUCCESS(ZwOpenKey(&handle, DELETE | KEY_QUERY_VALUE, &oa))) {
            if (carrierKeyOwned(c, handle)) {
                /* The system gives a driver it loaded an Enum subkey (its legacy device instance); a key
                 * with a subkey is not deleted. The key is the carrier's, so its Enum is too. */
                HANDLE sub = NULL;
                UNICODE_STRING enumName;
                RtlInitUnicodeString(&enumName, L"Enum");
                InitializeObjectAttributes(&oa, &enumName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, handle, NULL);
                if (NT_SUCCESS(ZwOpenKey(&sub, DELETE, &oa))) {
                    (void)ZwDeleteKey(sub);
                    ZwClose(sub);
                }
                status = ZwDeleteKey(handle);
                if (!NT_SUCCESS(status)) {
                    /* Volatile: gone at the next start of the system; a later start retakes it. */
                    WKCAR_HEX(WKCAR_PREFIX "carrier key kept status=", (ULONG)status);
                    WKCAR_TEXT("\n");
                }
            }
            ZwClose(handle);
        }
    }
    if (!(what & CARRIER_FILE)) return;
    status = carrierOpenOwned(c, DELETE, &handle);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) return;
    if (NT_SUCCESS(status)) {
        status = carrierDeleteOpen(handle);
        ZwClose(handle);
    }
    if (!NT_SUCCESS(status)) {
        /* An image still mapped cannot be deleted: the next start writes the file over once it can,
         * or refuses a name another file holds. */
        WKCAR_HEX(WKCAR_PREFIX "carrier file kept status=", (ULONG)status);
        WKCAR_TEXT("\n");
    }
}

/* The one way the carrier's key and file go: only once a lookup that succeeded finds no driver
 * of the carrier's name. A failed lookup, or a carrier still loaded, keeps them for a later stop. */
static void carrierCleanup(WK_CARRIER *c, unsigned what)
{
    CARRIER_MODULE found;
    NTSTATUS status;

    if (!what) return;
    status = carrierFind(c, &found);
    if (NT_SUCCESS(status) && !found.Object) {
        carrierRemove(c, what);
        return;
    }
    carrierRelease(&found);
    WKCAR_HEX(WKCAR_PREFIX "carrier kept status=", (ULONG)status);
    WKCAR_TEXT("\n");
}

/* Whether the driver object the carrier's name finds now is the one this start verified and holds:
 * the object ZwUnloadDriver will resolve from the key. */
static int carrierIsHeld(WK_CARRIER *c)
{
    CARRIER_MODULE now;
    int held;

    if (!c->Object || !NT_SUCCESS(carrierFind(c, &now))) return 0;
    held = now.Object == c->Object;
    carrierRelease(&now);
    return held;
}

/* Unloads the carrier through its key, while the reference to the carrier this start verified
 * (c->Object) is held, drops that reference (the image is unmapped with the last one) and
 * removes its key and file if it is gone. The key is checked to be the carrier's again first:
 * another key unloads nothing. Called only once no code of the vendor image can run: the native
 * withdrawal is complete or never began. A carrier still loaded keeps its key and file, so the
 * next start reuses it and a later stop can unload it. */
static NTSTATUS WkCarUnload(WK_CARRIER *c)
{
    UNICODE_STRING name;
    NTSTATUS status;

    if (!carrierKeyIsOwn(c)) {
        status = STATUS_OBJECT_NAME_COLLISION;
        WKCAR_TEXT(WKCAR_PREFIX "carrier unload refused: its key is not the carrier's\n");
    } else if (!carrierIsHeld(c)) {
        status = STATUS_OBJECT_NAME_COLLISION;
        WKCAR_TEXT(WKCAR_PREFIX "carrier unload refused: its name is not the carrier held\n");
    } else {
        RtlInitUnicodeString(&name, c->Key);
        status = ZwUnloadDriver(&name);
    }
    WKCAR_HEX(WKCAR_PREFIX "carrier unload status=", (ULONG)status);
    WKCAR_TEXT("\n");
    c->Base = NULL;
    if (c->Object) {
        ObDereferenceObject(c->Object);
        c->Object = NULL;
    }
    carrierCleanup(c, CARRIER_KEY | CARRIER_FILE);
    return status;
}

/* Plans, writes and loads the carrier, or reuses a matching one already loaded. With tableSize,
 * the carrier has a WKUNW section of that size whose first directorySize bytes its exception
 * directory names (record 0127, section 4.2). A transactional owner
 * requires a fresh load so rollback affects only its own attempt. */
static NTSTATUS WkCarLoad(WK_CARRIER *c, PUNICODE_STRING path, const UCHAR *file, ULONG fileSize,
                          ULONG tableSize, ULONG directorySize, int reuse)
{
    CARRIER_MODULE found;
    UNICODE_STRING name;
    PUCHAR bytes;
    NTSTATUS status;
    int fileOwned = 0, keyOwned = 0;
    int planned = WkN6CarrierPlan(file, fileSize, &c->Plan);

    if (planned == WKN6C_OK && tableSize) planned = WkN6CarrierPlanUnwind(&c->Plan, tableSize, directorySize);

    WKCAR_HEX(WKCAR_PREFIX "carrier plan status=", (ULONG)planned);
    WKCAR_HEX(" image=", c->Plan.ImageSize);
    WKCAR_TEXT("\n");
    if (planned == WKN6C_GAP) WKCAR_TEXT(WKCAR_PREFIX "carrier refused: the vendor's first section is past the carrier's headers\n");
    if (planned != WKN6C_OK) return STATUS_DRIVER_UNABLE_TO_LOAD;
    status = carrierNames(c, path);
    if (!NT_SUCCESS(status)) {
        WKCAR_TEXT(WKCAR_PREFIX "carrier refused: service name\n");
        return status;
    }
    /* The carrier this vendor image needs, built first: a loaded one is compared with it whole. */
    bytes = ExAllocatePoolWithTag(PagedPool, c->Plan.FileSize, WKCAR_TAG);
    if (!bytes) return STATUS_INSUFFICIENT_RESOURCES;
    if (WkN6CarrierWrite(file, fileSize, &c->Plan, bytes, c->Plan.FileSize) != WKN6C_OK) {
        status = STATUS_DRIVER_UNABLE_TO_LOAD;
        goto done;
    }
    status = carrierFind(c, &found);
    if (!NT_SUCCESS(status)) {
        WKCAR_HEX(WKCAR_PREFIX "carrier refused: driver lookup status=", (ULONG)status);
        WKCAR_TEXT("\n");
        goto done;
    }
    if (found.Object) {
        if (!reuse) {
            carrierRelease(&found);
            status = STATUS_OBJECT_NAME_COLLISION;
            goto done;
        }
        /* A driver of the carrier's name: used or unloaded only if its key is the carrier's
         * and its image a carrier of this project's. */
        if (!carrierKeyIsOwn(c) || WkN6CarrierIsMapped(found.Base, found.Size) != WKN6C_OK) {
            WKCAR_TEXT(WKCAR_PREFIX "carrier refused: a driver of its name is not a carrier\n");
            carrierRelease(&found);
            status = STATUS_OBJECT_NAME_COLLISION;
            goto done;
        }
        if (WkN6CarrierMatches(found.Base, found.Size, &c->Plan, bytes) == WKN6C_OK) {
            WKCAR_TEXT(WKCAR_PREFIX "carrier reused\n");
            c->Object = found.Object;
            c->Base = found.Base;
            goto done;
        }
        /* A carrier of another vendor build: nothing of it runs (its stop completed). */
        WKCAR_TEXT(WKCAR_PREFIX "carrier stale\n");
        c->Object = found.Object;                   /* held through its unload */
        found.Object = NULL;
        status = WkCarUnload(c);
        if (NT_SUCCESS(status)) status = carrierFind(c, &found);
        if (NT_SUCCESS(status) && found.Object) status = STATUS_DRIVER_UNABLE_TO_LOAD;
        carrierRelease(&found);
        if (!NT_SUCCESS(status)) {
            status = STATUS_DRIVER_UNABLE_TO_LOAD;
            goto done;
        }
    }
    status = carrierWriteFile(c, bytes, c->Plan.FileSize, &fileOwned);
    if (NT_SUCCESS(status)) status = carrierWriteKey(c, &keyOwned);
    if (!NT_SUCCESS(status)) {
        WKCAR_HEX(WKCAR_PREFIX "carrier write status=", (ULONG)status);
        WKCAR_TEXT("\n");
        carrierCleanup(c, (fileOwned ? CARRIER_FILE : 0) | (keyOwned ? CARRIER_KEY : 0));
        goto done;
    }
    RtlInitUnicodeString(&name, c->Key);
    status = ZwLoadDriver(&name);
    WKCAR_HEX(WKCAR_PREFIX "carrier load status=", (ULONG)status);
    WKCAR_TEXT("\n");
    DbgPrint(WKCAR_PREFIX "carrier load status=%08lx\n", (unsigned long)status);
    if (!NT_SUCCESS(status)) {
        carrierCleanup(c, CARRIER_KEY | CARRIER_FILE);
        goto done;
    }
    status = carrierFind(c, &found);
    if (!NT_SUCCESS(status) || !found.Object || WkN6CarrierMatches(found.Base, found.Size, &c->Plan, bytes) != WKN6C_OK) {
        WKCAR_TEXT(WKCAR_PREFIX "carrier mismatch\n");
        if (NT_SUCCESS(status) && !found.Object) {
            carrierCleanup(c, CARRIER_KEY | CARRIER_FILE); /* nothing of the name loaded */
        } else if (found.Object && WkN6CarrierIsMapped(found.Base, found.Size) == WKN6C_OK) {
            c->Object = found.Object;               /* a carrier, held through its unload */
            found.Object = NULL;
            (void)WkCarUnload(c);
        } else {
            /* What the name loaded is not known: nothing is unloaded or removed. */
            carrierRelease(&found);
            WKCAR_HEX(WKCAR_PREFIX "carrier kept status=", (ULONG)status);
            WKCAR_TEXT("\n");
        }
        status = STATUS_DRIVER_UNABLE_TO_LOAD;
        goto done;
    }
    c->Object = found.Object;
    c->Base = found.Base;
done:
    ExFreePool(bytes);
    return status;
}

/* Check, not assume (record 0121, step 6): the system's function table must
 * answer the vendor's first unwind entry, inside the carrier. */
static int WkCarUnwindFound(WK_CARRIER *c)
{
    ULONG64 found = 0;
    PVOID entry;
    ULONG begin;
    const UCHAR *pdata;

    /* The vendor's own table inside its image, or a WKUNW section's at its start. */
    if (c->Plan.ExceptionSize < 12 || (c->Plan.UnwSize ? c->Plan.ExceptionRva != c->Plan.UnwRva :
                                       c->Plan.ExceptionRva > c->Plan.VendorImageSize - 12)) {
        WKCAR_TEXT(WKCAR_PREFIX "carrier has no unwind entries\n");
        return 1;
    }
    pdata = c->Base + c->Plan.ExceptionRva;
    begin = (ULONG)pdata[0] | (ULONG)pdata[1] << 8 | (ULONG)pdata[2] << 16 | (ULONG)pdata[3] << 24;
    if (begin >= c->Plan.VendorImageSize) begin = c->Plan.VendorImageSize;   /* answered by no entry: refused below */
    entry = WKCAR_LOOKUP_FUNCTION((ULONG64)(ULONG_PTR)(c->Base + begin), &found);
    if (entry != (PVOID)pdata || found != (ULONG64)(ULONG_PTR)c->Base) {
        DbgPrint(WKCAR_PREFIX "carrier unwind lookup failed\n");
        WKCAR_TEXT(WKCAR_PREFIX "carrier unwind lookup failed\n");
        return 0;
    }
    WKCAR_TEXT(WKCAR_PREFIX "carrier unwind lookup ok\n");
    return 1;
}
