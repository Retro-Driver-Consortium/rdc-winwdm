/* The registry and the string routines for hosted drivers (design record
 * 0004, section 3.8): NT's registry calls over the platform's registry,
 * which on Windows 95 is the VMM registry with ANSI names and strings.
 *
 * NT paths name keys from \Registry\Machine and \Registry\User; the
 * platform's roots are HKEY_LOCAL_MACHINE and HKEY_USERS. Strings cross the
 * boundary as Latin-1: U+0000 to U+00FF are the byte of the same value, so
 * the ANSI code page's ASCII half (all the drivers' names use) round-trips
 * and nothing is lost silently beyond it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "vxd_host.h"

/* WK_ASCII: Windows 95 keeps registry strings in the system's ANSI code
 * page, and the VMM gives a VxD no conversion of its own (record 0004,
 * section 3.8). Stage 2 converts ASCII only: a registry name or string with
 * a character above 7Fh, either way, is refused (STATUS_UNMAPPABLE_CHARACTER,
 * or FALSE from the helpers); the RTL string routines give NT's default
 * character '?' for such a character instead. */

#define WK_PATH_BYTES 512
#define WK_NAME_CHARS 256
#define WK_REG_SZ        1
#define WK_REG_EXPAND_SZ 2
#define WK_REG_DWORD     4
#define WK_REG_MULTI_SZ  7
#define WK_REG_NONE      0

/* ------------------------------------------------------------ helpers */

static void zero(void *p, ULONG n) { UCHAR *b = p; while (n--) *b++ = 0; }
static void copy(void *d, const void *s, ULONG n)
{
    UCHAR *a = d;
    const UCHAR *b = s;
    while (n--) *a++ = *b++;
}
static ULONG wideLength(PCWSTR s) { ULONG n = 0; if (s) while (s[n]) ++n; return n; }
static int lowerA(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static BOOLEAN isString(ULONG type)
{
    return type == WK_REG_SZ || type == WK_REG_EXPAND_SZ || type == WK_REG_MULTI_SZ;
}

/* The map of Win32 errors the platform returns to what NT's callers test. */
static NTSTATUS fromWin32(LONG error)
{
    switch (error) {
    case WK_ERROR_SUCCESS: return STATUS_SUCCESS;
    case WK_ERROR_FILE_NOT_FOUND: return STATUS_OBJECT_NAME_NOT_FOUND;
    case WK_ERROR_MORE_DATA: return STATUS_BUFFER_OVERFLOW;
    case WK_ERROR_NO_MORE_ITEMS: return STATUS_NO_MORE_ENTRIES;
    default: return STATUS_UNSUCCESSFUL;
    }
}

static BOOLEAN wideToAnsiZ(PCWSTR source, ULONG chars, PSTR target, ULONG bytes)
{
    ULONG i;
    if (chars + 1 > bytes) return FALSE;
    for (i = 0; i < chars; ++i) {
        if (source[i] > 0x7f) return FALSE;    /* ASCII only: see WK_ASCII below */
        target[i] = (char)source[i];
    }
    target[chars] = 0;
    return TRUE;
}

BOOLEAN WkUnicodeToAnsi(PCUNICODE_STRING source, PSTR target, ULONG bytes)
{
    if (!target || !bytes) return FALSE;
    if (!source || !source->Buffer) { target[0] = 0; return TRUE; }
    return wideToAnsiZ(source->Buffer, source->Length / sizeof(WCHAR), target, bytes);
}

BOOLEAN WkAnsiToUnicode(PCSTR source, PWSTR target, ULONG bytes, PUSHORT lengthBytes)
{
    ULONG n = 0, i;
    if (source) while (source[n]) ++n;
    if (!target || (n + 1) * sizeof(WCHAR) > bytes || n * sizeof(WCHAR) > 0xfffe) return FALSE;
    for (i = 0; i < n; ++i) {
        if ((UCHAR)source[i] > 0x7f) return FALSE;
        target[i] = (UCHAR)source[i];
    }
    target[n] = 0;
    if (lengthBytes) *lengthBytes = (USHORT)(n * sizeof(WCHAR));
    return TRUE;
}

/* ------------------------------------------------------------- paths */

static const char *const relativeRoots[] = {
    "",
    "\\Registry\\Machine\\System\\CurrentControlSet\\Services",
    "\\Registry\\Machine\\System\\CurrentControlSet\\Control",
    "\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion",
    "\\Registry\\Machine\\Hardware\\DeviceMap",
    "\\Registry\\User\\.Default",
};

/* How many characters of s the prefix covers, when it ends at a separator. */
static ULONG matchRoot(PCSTR s, PCSTR prefix)
{
    ULONG n = 0;
    while (prefix[n]) {
        if (lowerA((UCHAR)s[n]) != lowerA((UCHAR)prefix[n])) return 0;
        ++n;
    }
    return s[n] == 0 || s[n] == '\\' ? n : 0;
}

/* An absolute NT path in buffer becomes a platform root and the subkey
 * behind it, moved to the front of buffer. */
static NTSTATUS splitAbsolute(PSTR buffer, WK_HKEY *root)
{
    ULONG n, i;
    if ((n = matchRoot(buffer, "\\Registry\\Machine")) != 0) *root = WK_HKEY_LOCAL_MACHINE;
    else if ((n = matchRoot(buffer, "\\Registry\\User")) != 0) *root = WK_HKEY_USERS;
    else if (buffer[0] && buffer[0] != '\\') {
        /* NTKERN's Windows 9x form, the one DriverEntry is given here too
         * (record 0004, section 3.8): System\CurrentControlSet\..., under
         * HKEY_LOCAL_MACHINE. */
        *root = WK_HKEY_LOCAL_MACHINE;
        return STATUS_SUCCESS;
    } else return STATUS_OBJECT_PATH_SYNTAX_BAD;
    while (buffer[n] == '\\') ++n;
    for (i = 0; buffer[n + i]; ++i) buffer[i] = buffer[n + i];
    buffer[i] = 0;
    return STATUS_SUCCESS;
}

static BOOLEAN appendA(PSTR buffer, ULONG *used, PCSTR text)
{
    while (*text) {
        if (*used + 1 >= WK_PATH_BYTES) return FALSE;
        buffer[(*used)++] = *text++;
    }
    buffer[*used] = 0;
    return TRUE;
}

static BOOLEAN appendW(PSTR buffer, ULONG *used, PCWSTR text, ULONG chars)
{
    ULONG i;
    for (i = 0; i < chars; ++i) {
        if (*used + 1 >= WK_PATH_BYTES) return FALSE;
        if (text[i] > 0x7f) return FALSE;
        buffer[(*used)++] = (char)text[i];
    }
    buffer[*used] = 0;
    return TRUE;
}

/* An open key: its platform handle and where it is, which the platform does
 * not tell of a handle and ZwQueryKey, ZwDeleteKey and names relative to it
 * need. A deleted key's handle is open to ZwClose only. */
typedef struct _WK_KEY {
    struct _WK_KEY *Next;
    WK_HKEY Key, Root;
    BOOLEAN Deleted;
    char Path[1];                      /* under Root, "" for the root itself */
} WK_KEY;
static WK_KEY *openKeys;

static WK_KEY *recordOfHandle(HANDLE handle)
{
    ULONG_PTR value;
    if (!WkHandleLookup(handle, WK_HANDLE_KEY, &value) || ((WK_KEY *)value)->Deleted) return NULL;
    return (WK_KEY *)value;
}

static BOOLEAN keyOfHandle(HANDLE handle, WK_HKEY *key)
{
    WK_KEY *record = recordOfHandle(handle);
    if (!record) return FALSE;
    *key = record->Key;
    return TRUE;
}

/* A handle for an open platform key, which is closed when none can be had. */
static NTSTATUS handleOf(WK_HKEY key, WK_HKEY root, PCSTR parent, PCSTR path, PHANDLE handle)
{
    ULONG p = 0, n = 0, i;
    WK_KEY *record;
    while (parent[p]) ++p;
    while (path[n]) ++n;
    record = WkPoolAllocate(sizeof(*record) + p + 1 + n);
    if (record) {
        record->Key = key;
        record->Root = root;
        record->Deleted = FALSE;
        for (i = 0; i < p; ++i) record->Path[i] = parent[i];
        if (p && n) record->Path[p++] = '\\';
        for (i = 0; i < n; ++i) record->Path[p + i] = path[i];
        /* A name may end in separators: the path is the key's alone. */
        for (i = p + n; i && record->Path[i - 1] == '\\'; --i) ;
        record->Path[i] = 0;
        *handle = WkHandleCreate(WK_HANDLE_KEY, (ULONG_PTR)record);
        if (*handle) {
            record->Next = openKeys;
            openKeys = record;
            return STATUS_SUCCESS;
        }
        WkPoolFree(record);
    }
    WkPlatRegCloseKey(key);
    return STATUS_INSUFFICIENT_RESOURCES;
}

VOID WkRegCloseKey(ULONG_PTR value)
{
    WK_KEY *record = (WK_KEY *)value, **link;
    for (link = &openKeys; *link && *link != record; link = &(*link)->Next) ;
    if (!*link) return;
    *link = record->Next;
    if (!record->Deleted) WkPlatRegCloseKey(record->Key);
    WkPoolFree(record);
}

/* RtlXxxRegistry's RelativeTo and Path: a root and, in buffer, the subkey. */
static NTSTATUS locate(ULONG relativeTo, PCWSTR path, PSTR buffer, WK_HKEY *root)
{
    ULONG used = 0, base = relativeTo & ~(RTL_REGISTRY_OPTIONAL | RTL_REGISTRY_HANDLE);
    buffer[0] = 0;
    if (relativeTo & RTL_REGISTRY_HANDLE)
        return keyOfHandle((HANDLE)path, root) ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
    if (base >= sizeof(relativeRoots) / sizeof(relativeRoots[0])) return STATUS_INVALID_PARAMETER;
    if (!appendA(buffer, &used, relativeRoots[base])) return STATUS_NAME_TOO_LONG;
    if (path && path[0]) {
        if (base != RTL_REGISTRY_ABSOLUTE) {
            while (*path == '\\') ++path;
            if (!appendA(buffer, &used, "\\")) return STATUS_NAME_TOO_LONG;
        }
        if (!appendW(buffer, &used, path, wideLength(path))) return STATUS_NAME_TOO_LONG;
    }
    return splitAbsolute(buffer, root);
}

/* OBJECT_ATTRIBUTES: a name relative to RootDirectory, or absolute. */
static NTSTATUS locateAttributes(POBJECT_ATTRIBUTES attributes, PSTR buffer, WK_HKEY *root, WK_KEY **parent)
{
    ULONG used = 0;
    PCUNICODE_STRING name;
    buffer[0] = 0;
    *parent = NULL;
    if (!attributes) return STATUS_INVALID_PARAMETER;
    name = attributes->ObjectName;
    if (attributes->RootDirectory) {
        PCWSTR text = name && name->Buffer ? name->Buffer : NULL;
        ULONG chars = text ? name->Length / sizeof(WCHAR) : 0;
        *parent = recordOfHandle(attributes->RootDirectory);
        if (!*parent) return STATUS_INVALID_HANDLE;
        *root = (*parent)->Key;
        while (chars && *text == '\\') ++text, --chars;
        return appendW(buffer, &used, text, chars) ? STATUS_SUCCESS : STATUS_NAME_TOO_LONG;
    }
    if (!name || !name->Buffer) return STATUS_OBJECT_NAME_INVALID;
    if (!appendW(buffer, &used, name->Buffer, name->Length / sizeof(WCHAR))) return STATUS_NAME_TOO_LONG;
    return splitAbsolute(buffer, root);
}

/* The key at root\sub; owned tells the caller to close it. */
static NTSTATUS openAt(WK_HKEY root, PCSTR sub, BOOLEAN create, WK_HKEY *key, BOOLEAN *owned)
{
    LONG error;
    if (!sub[0]) { *key = root; *owned = FALSE; return STATUS_SUCCESS; }
    error = create ? WkPlatRegCreateKey(root, sub, key) : WkPlatRegOpenKey(root, sub, key);
    *owned = error == WK_ERROR_SUCCESS;
    return fromWin32(error);
}

static PSTR pathBuffer(void) { return WkPoolAllocate(WK_PATH_BYTES); }

/* ------------------------------------------------------------- values */

/* A value as NT callers see it: strings in Unicode with their terminators.
 * *data is pool the caller frees. */
static NTSTATUS readValue(WK_HKEY key, PCSTR name, PULONG type, PUCHAR *data, PULONG bytes)
{
    ULONG size = 0, t = 0, i, out;
    PUCHAR raw;
    PWSTR wide;
    LONG error = WkPlatRegQueryValue(key, name, &t, NULL, &size);
    if (error != WK_ERROR_SUCCESS && error != WK_ERROR_MORE_DATA) return fromWin32(error);
    raw = WkPoolAllocate(size + 2);
    if (!raw) return STATUS_INSUFFICIENT_RESOURCES;
    error = WkPlatRegQueryValue(key, name, &t, raw, &size);
    if (error != WK_ERROR_SUCCESS) { WkPoolFree(raw); return fromWin32(error); }
    *type = t;
    if (!isString(t)) { *data = raw; *bytes = size; return STATUS_SUCCESS; }
    /* Readers of NT strings rely on the terminators the data may lack. */
    out = size;
    if (!out || raw[out - 1]) raw[out++] = 0;
    if (t == WK_REG_MULTI_SZ && (out < 2 || raw[out - 2])) raw[out++] = 0;
    wide = WkPoolAllocate(out * sizeof(WCHAR));
    if (!wide) { WkPoolFree(raw); return STATUS_INSUFFICIENT_RESOURCES; }
    for (i = 0; i < out; ++i) {
        if (raw[i] > 0x7f) {
            WkPoolFree(wide);
            WkPoolFree(raw);
            return STATUS_UNMAPPABLE_CHARACTER;
        }
        wide[i] = raw[i];
    }
    WkPoolFree(raw);
    *data = (PUCHAR)wide;
    *bytes = out * sizeof(WCHAR);
    return STATUS_SUCCESS;
}

static NTSTATUS writeValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    ULONG chars, i;
    PSTR narrow;
    LONG error;
    if (!isString(type)) return fromWin32(WkPlatRegSetValue(key, name, type, data, bytes));
    chars = bytes / sizeof(WCHAR);
    narrow = WkPoolAllocate(chars + 1);
    if (!narrow) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < chars; ++i) {
        WCHAR c = ((const WCHAR *)data)[i];
        if (c > 0x7f) {
            WkPoolFree(narrow);
            return STATUS_UNMAPPABLE_CHARACTER;
        }
        narrow[i] = (char)c;
    }
    error = WkPlatRegSetValue(key, name, type, narrow, chars);
    WkPoolFree(narrow);
    return fromWin32(error);
}

static BOOLEAN nameOf(PCUNICODE_STRING name, PSTR target)
{
    if (!name || !name->Buffer || !name->Length) { target[0] = 0; return TRUE; }
    return WkUnicodeToAnsi(name, target, WK_NAME_CHARS);
}

/* --------------------------------------------------------- Zw calls */

static NTSTATUS openKey(PHANDLE result, POBJECT_ATTRIBUTES attributes, BOOLEAN create, PULONG disposition)
{
    PSTR path;
    WK_HKEY root, key;
    WK_KEY *parent;
    LONG error;
    NTSTATUS status;
    if (!result) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    path = pathBuffer();
    if (!path) return STATUS_INSUFFICIENT_RESOURCES;
    status = locateAttributes(attributes, path, &root, &parent);
    if (NT_SUCCESS(status)) {
        /* A new handle even for the root itself: the caller closes it. */
        error = WkPlatRegOpenKey(root, path, &key);
        if (disposition) *disposition = REG_OPENED_EXISTING_KEY;
        if (error == WK_ERROR_FILE_NOT_FOUND && create) {
            error = WkPlatRegCreateKey(root, path, &key);
            if (disposition) *disposition = REG_CREATED_NEW_KEY;
        }
        status = fromWin32(error);
        if (NT_SUCCESS(status))
            status = handleOf(key, parent ? parent->Root : root, parent ? parent->Path : "", path, result);
    }
    WkPoolFree(path);
    return status;
}

static NTSTATUS NTAPI wvZwOpenKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    (void)access;
    return openKey(result, attributes, FALSE, NULL);
}

static NTSTATUS NTAPI wvZwCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    ULONG titleIndex, PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    (void)access; (void)titleIndex; (void)className; (void)options;
    return openKey(result, attributes, TRUE, disposition);
}

/* Fills an information structure: its fixed part first, then as much of
 * the variable part as fits, with NT's two answers for a short buffer. */
static NTSTATUS deliver(PVOID buffer, ULONG length, PULONG resultLength,
    const VOID *fixed, ULONG fixedBytes, ULONG nameOffset, PCSTR name,
    ULONG dataOffset, const VOID *data, ULONG dataBytes)
{
    ULONG nameChars = 0, required, i;
    while (name && name[nameChars]) ++nameChars;
    required = name ? nameOffset + nameChars * sizeof(WCHAR) : 0;
    if (data) required = dataOffset + dataBytes;
    if (required < fixedBytes) required = fixedBytes;
    if (resultLength) *resultLength = required;
    if (length < fixedBytes) return STATUS_BUFFER_TOO_SMALL;
    copy(buffer, fixed, fixedBytes);
    for (i = 0; name && i < nameChars && nameOffset + (i + 1) * sizeof(WCHAR) <= length; ++i)
        ((PWCHAR)((PUCHAR)buffer + nameOffset))[i] = (UCHAR)name[i];
    if (data) {
        ULONG fit = length > dataOffset ? length - dataOffset : 0;
        copy((PUCHAR)buffer + dataOffset, data, fit < dataBytes ? fit : dataBytes);
    }
    return length < required ? STATUS_BUFFER_OVERFLOW : STATUS_SUCCESS;
}

static NTSTATUS describeValue(PCSTR name, ULONG type, const UCHAR *data, ULONG bytes,
    KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG resultLength)
{
    ULONG nameChars = 0;
    while (name[nameChars]) ++nameChars;
    switch (kind) {
    case KeyValueBasicInformation: {
        KEY_VALUE_BASIC_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name);
        zero(&fixed, sizeof(fixed));
        fixed.Type = type;
        fixed.NameLength = nameChars * sizeof(WCHAR);
        return deliver(buffer, length, resultLength, &fixed, at, at, name, 0, NULL, 0);
    }
    case KeyValueFullInformation: {
        KEY_VALUE_FULL_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_VALUE_FULL_INFORMATION, Name);
        zero(&fixed, sizeof(fixed));
        fixed.Type = type;
        fixed.NameLength = nameChars * sizeof(WCHAR);
        fixed.DataOffset = (at + fixed.NameLength + 3) & ~3UL;
        fixed.DataLength = bytes;
        return deliver(buffer, length, resultLength, &fixed, at, at, name, fixed.DataOffset, data, bytes);
    }
    case KeyValuePartialInformation: {
        KEY_VALUE_PARTIAL_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
        zero(&fixed, sizeof(fixed));
        fixed.Type = type;
        fixed.DataLength = bytes;
        return deliver(buffer, length, resultLength, &fixed, at, 0, NULL, at, data, bytes);
    }
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

static NTSTATUS NTAPI wvZwQueryValueKey(HANDLE handle, PUNICODE_STRING valueName,
    KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG resultLength)
{
    char name[WK_NAME_CHARS];
    WK_HKEY key;
    ULONG type, bytes;
    PUCHAR data;
    NTSTATUS status;
    if (!keyOfHandle(handle, &key)) return STATUS_INVALID_HANDLE;
    if (!nameOf(valueName, name)) return STATUS_NAME_TOO_LONG;
    status = readValue(key, name, &type, &data, &bytes);
    if (!NT_SUCCESS(status)) return status;
    status = describeValue(name, type, data, bytes, kind, buffer, length, resultLength);
    WkPoolFree(data);
    return status;
}

static NTSTATUS NTAPI wvZwSetValueKey(HANDLE handle, PUNICODE_STRING valueName, ULONG titleIndex,
    ULONG type, PVOID data, ULONG bytes)
{
    char name[WK_NAME_CHARS];
    WK_HKEY key;
    (void)titleIndex;
    if (!keyOfHandle(handle, &key)) return STATUS_INVALID_HANDLE;
    if (!nameOf(valueName, name)) return STATUS_NAME_TOO_LONG;
    return writeValue(key, name, type, data, bytes);
}

static NTSTATUS NTAPI wvZwDeleteValueKey(HANDLE handle, PUNICODE_STRING valueName)
{
    char name[WK_NAME_CHARS];
    WK_HKEY key;
    if (!keyOfHandle(handle, &key)) return STATUS_INVALID_HANDLE;
    if (!nameOf(valueName, name)) return STATUS_NAME_TOO_LONG;
    return fromWin32(WkPlatRegDeleteValue(key, name));
}

static NTSTATUS valueNameAt(WK_HKEY key, ULONG index, PSTR name);

/* The counts and the longest of key's subkeys and values, in NT's lengths;
 * what cannot be read as Unicode is counted and has no length. */
static VOID measureKey(WK_HKEY key, KEY_FULL_INFORMATION *fixed)
{
    char name[WK_NAME_CHARS];
    ULONG i, chars, type, bytes;
    PUCHAR data;
    for (i = 0; WkPlatRegEnumKey(key, i, name, sizeof(name)) == WK_ERROR_SUCCESS; ++i) {
        for (chars = 0; name[chars]; ++chars) ;
        if (chars * sizeof(WCHAR) > fixed->MaxNameLen) fixed->MaxNameLen = chars * sizeof(WCHAR);
    }
    fixed->SubKeys = i;
    for (i = 0; NT_SUCCESS(valueNameAt(key, i, name)); ++i) {
        for (chars = 0; name[chars]; ++chars) ;
        if (chars * sizeof(WCHAR) > fixed->MaxValueNameLen) fixed->MaxValueNameLen = chars * sizeof(WCHAR);
        if (!NT_SUCCESS(readValue(key, name, &type, &data, &bytes))) continue;
        WkPoolFree(data);
        if (bytes > fixed->MaxValueDataLen) fixed->MaxValueDataLen = bytes;
    }
    fixed->Values = i;
}

/* A key's information for ZwQueryKey and ZwEnumerateKey; key is asked for
 * the full form only. Windows 95 keeps no class, title or write time. */
static NTSTATUS describeKey(WK_HKEY key, PCSTR name, KEY_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    ULONG chars = 0;
    while (name[chars]) ++chars;
    switch (kind) {
    case KeyBasicInformation: {
        KEY_BASIC_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_BASIC_INFORMATION, Name);
        zero(&fixed, sizeof(fixed));
        fixed.NameLength = chars * sizeof(WCHAR);
        return deliver(buffer, length, resultLength, &fixed, at, at, name, 0, NULL, 0);
    }
    case KeyNodeInformation: {
        KEY_NODE_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_NODE_INFORMATION, Name);
        zero(&fixed, sizeof(fixed));
        fixed.ClassOffset = 0xffffffffUL;
        fixed.NameLength = chars * sizeof(WCHAR);
        return deliver(buffer, length, resultLength, &fixed, at, at, name, 0, NULL, 0);
    }
    case KeyFullInformation: {
        KEY_FULL_INFORMATION fixed;
        zero(&fixed, sizeof(fixed));
        fixed.ClassOffset = 0xffffffffUL;
        measureKey(key, &fixed);
        return deliver(buffer, length, resultLength, &fixed, (ULONG)FIELD_OFFSET(KEY_FULL_INFORMATION, Class),
            0, NULL, 0, NULL, 0);
    }
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

static NTSTATUS NTAPI wvZwEnumerateKey(HANDLE handle, ULONG index, KEY_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    char name[WK_NAME_CHARS];
    WK_HKEY key, subkey;
    NTSTATUS status;
    LONG error;
    if (!keyOfHandle(handle, &key)) return STATUS_INVALID_HANDLE;
    error = WkPlatRegEnumKey(key, index, name, sizeof(name));
    if (error != WK_ERROR_SUCCESS) return fromWin32(error);
    if (kind != KeyFullInformation) return describeKey(key, name, kind, buffer, length, resultLength);
    error = WkPlatRegOpenKey(key, name, &subkey);
    if (error != WK_ERROR_SUCCESS) return fromWin32(error);
    status = describeKey(subkey, name, kind, buffer, length, resultLength);
    WkPlatRegCloseKey(subkey);
    return status;
}

static NTSTATUS NTAPI wvZwQueryKey(HANDLE handle, KEY_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    WK_KEY *record = recordOfHandle(handle);
    PCSTR name, p;
    if (!record) return STATUS_INVALID_HANDLE;
    if (record->Path[0]) name = record->Path;
    else name = record->Root == WK_HKEY_LOCAL_MACHINE ? "MACHINE" : record->Root == WK_HKEY_USERS ? "USER" : "";
    for (p = name; *p; ++p) if (*p == '\\') name = p + 1;
    return describeKey(record->Key, name, kind, buffer, length, resultLength);
}

static BOOLEAN samePath(PCSTR a, PCSTR b)
{
    while (*a && lowerA((UCHAR)*a) == lowerA((UCHAR)*b)) ++a, ++b;
    return !*a && !*b;
}

/* NT refuses a key that has subkeys; the platform would take them with it.
 * Every handle to the key is invalid from here on (the 98 SE DDK's
 * documentation of ZwDeleteKey). */
static NTSTATUS NTAPI wvZwDeleteKey(HANDLE handle)
{
    WK_KEY *record = recordOfHandle(handle), *other;
    char name[WK_NAME_CHARS];
    LONG error;
    if (!record) return STATUS_INVALID_HANDLE;
    if (!record->Path[0] || WkPlatRegEnumKey(record->Key, 0, name, sizeof(name)) != WK_ERROR_NO_MORE_ITEMS)
        return STATUS_CANNOT_DELETE;
    error = WkPlatRegDeleteKey(record->Root, record->Path);
    if (error != WK_ERROR_SUCCESS) return fromWin32(error);
    for (other = openKeys; other; other = other->Next)
        if (!other->Deleted && other->Root == record->Root && samePath(other->Path, record->Path)) {
            other->Deleted = TRUE;
            WkPlatRegCloseKey(other->Key);
        }
    return STATUS_SUCCESS;
}

/* The index-th value's name; FALSE with the status when there is none. */
static NTSTATUS valueNameAt(WK_HKEY key, ULONG index, PSTR name)
{
    ULONG chars = WK_NAME_CHARS, type = 0, bytes = 0;
    return fromWin32(WkPlatRegEnumValue(key, index, name, &chars, &type, NULL, &bytes));
}

static NTSTATUS NTAPI wvZwEnumerateValueKey(HANDLE handle, ULONG index, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    char name[WK_NAME_CHARS];
    WK_HKEY key;
    ULONG type, bytes;
    PUCHAR data;
    NTSTATUS status;
    if (!keyOfHandle(handle, &key)) return STATUS_INVALID_HANDLE;
    status = valueNameAt(key, index, name);
    if (!NT_SUCCESS(status)) return status;
    status = readValue(key, name, &type, &data, &bytes);
    if (!NT_SUCCESS(status)) return status;
    status = describeValue(name, type, data, bytes, kind, buffer, length, resultLength);
    WkPoolFree(data);
    return status;
}

NTSTATUS WkRegOpenAnsi(WK_HKEY root, PCSTR subkey, BOOLEAN create, PHANDLE handle)
{
    WK_HKEY key;
    LONG error;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    error = WkPlatRegOpenKey(root, subkey ? subkey : "", &key);
    if (error == WK_ERROR_FILE_NOT_FOUND && create) error = WkPlatRegCreateKey(root, subkey ? subkey : "", &key);
    if (error != WK_ERROR_SUCCESS) return fromWin32(error);
    return handleOf(key, root, "", subkey ? subkey : "", handle);
}

/* ---------------------------------------------- the RtlXxx registry */

static NTSTATUS NTAPI wvRtlWriteRegistryValue(ULONG relativeTo, PCWSTR path, PCWSTR valueName,
    ULONG type, PVOID data, ULONG bytes)
{
    char name[WK_NAME_CHARS];
    PSTR sub = pathBuffer();
    WK_HKEY root, key;
    BOOLEAN owned = FALSE;
    NTSTATUS status;
    if (!sub) return STATUS_INSUFFICIENT_RESOURCES;
    status = locate(relativeTo, path, sub, &root);
    name[0] = 0;
    if (NT_SUCCESS(status) && valueName && !wideToAnsiZ(valueName, wideLength(valueName), name, sizeof(name)))
        status = STATUS_NAME_TOO_LONG;
    if (NT_SUCCESS(status)) status = openAt(root, sub, TRUE, &key, &owned);
    if (NT_SUCCESS(status)) status = writeValue(key, name, type, data, bytes);
    if (owned) WkPlatRegCloseKey(key);
    WkPoolFree(sub);
    return status;
}

static NTSTATUS NTAPI wvRtlDeleteRegistryValue(ULONG relativeTo, PCWSTR path, PCWSTR valueName)
{
    char name[WK_NAME_CHARS];
    PSTR sub = pathBuffer();
    WK_HKEY root, key;
    BOOLEAN owned = FALSE;
    NTSTATUS status;
    if (!sub) return STATUS_INSUFFICIENT_RESOURCES;
    status = locate(relativeTo, path, sub, &root);
    name[0] = 0;
    if (NT_SUCCESS(status) && valueName && !wideToAnsiZ(valueName, wideLength(valueName), name, sizeof(name)))
        status = STATUS_NAME_TOO_LONG;
    if (NT_SUCCESS(status)) status = openAt(root, sub, FALSE, &key, &owned);
    if (NT_SUCCESS(status)) status = fromWin32(WkPlatRegDeleteValue(key, name));
    if (owned) WkPlatRegCloseKey(key);
    WkPoolFree(sub);
    return status;
}

static NTSTATUS checkOrCreate(ULONG relativeTo, PCWSTR path, BOOLEAN create)
{
    PSTR sub = pathBuffer();
    WK_HKEY root, key;
    BOOLEAN owned = FALSE;
    NTSTATUS status;
    if (!sub) return STATUS_INSUFFICIENT_RESOURCES;
    status = locate(relativeTo, path, sub, &root);
    if (NT_SUCCESS(status)) status = openAt(root, sub, create, &key, &owned);
    if (owned) WkPlatRegCloseKey(key);
    WkPoolFree(sub);
    return status;
}

static NTSTATUS NTAPI wvRtlCheckRegistryKey(ULONG relativeTo, PWSTR path)
{
    return checkOrCreate(relativeTo, path, FALSE);
}

static NTSTATUS NTAPI wvRtlCreateRegistryKey(ULONG relativeTo, PWSTR path)
{
    return checkOrCreate(relativeTo, path, TRUE);
}

/* One value handed to a table entry: its DIRECT target or its routine. */
static NTSTATUS hand(PRTL_QUERY_REGISTRY_TABLE entry, PWSTR name, ULONG type,
    PVOID data, ULONG bytes, PVOID context)
{
    if (entry->Flags & RTL_QUERY_REGISTRY_DIRECT) {
        if (isString(type)) {
            PUNICODE_STRING target = entry->EntryContext;
            ULONG keep = bytes >= sizeof(WCHAR) ? bytes - sizeof(WCHAR) : 0;
            if (bytes > 0xfffe) return STATUS_BUFFER_TOO_SMALL;
            if (!target->Buffer) {
                target->Buffer = WkPoolAllocate(bytes ? bytes : sizeof(WCHAR));
                if (!target->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
                target->MaximumLength = (USHORT)(bytes ? bytes : sizeof(WCHAR));
            } else if (bytes > target->MaximumLength) {
                return STATUS_BUFFER_TOO_SMALL;
            }
            copy(target->Buffer, data, bytes);
            target->Length = (USHORT)keep;
        } else if (bytes <= sizeof(ULONG)) {
            copy(entry->EntryContext, data, bytes);
        } else {
            /* NT's form: a leading signed size; negative means data only,
             * positive means length, type, then data. */
            LONG size = *(PLONG)entry->EntryContext;
            if (size < 0) {
                if ((ULONG)-size < bytes) return STATUS_BUFFER_TOO_SMALL;
                copy(entry->EntryContext, data, bytes);
            } else {
                PULONG header = entry->EntryContext;
                if ((ULONG)size < bytes + 2 * sizeof(ULONG)) return STATUS_BUFFER_TOO_SMALL;
                header[0] = bytes;
                header[1] = type;
                copy(header + 2, data, bytes);
            }
        }
        return STATUS_SUCCESS;
    }
    if (!entry->QueryRoutine) return STATUS_SUCCESS;
    if (type == WK_REG_MULTI_SZ && !(entry->Flags & RTL_QUERY_REGISTRY_NOEXPAND)) {
        PWSTR item = data, end = (PWSTR)((PUCHAR)data + bytes);
        while (item < end && *item) {
            ULONG chars = 0;
            NTSTATUS status;
            while (item + chars < end && item[chars]) ++chars;
            status = entry->QueryRoutine(name, WK_REG_SZ, item, (chars + 1) * sizeof(WCHAR),
                context, entry->EntryContext);
            if (!NT_SUCCESS(status)) return status;
            item += chars + 1;
        }
        return STATUS_SUCCESS;
    }
    /* No environment to expand against: an expandable string is itself. */
    if (type == WK_REG_EXPAND_SZ && !(entry->Flags & RTL_QUERY_REGISTRY_NOEXPAND)) type = WK_REG_SZ;
    return entry->QueryRoutine(name, type, data, bytes, context, entry->EntryContext);
}

/* Reads one named value of key (or none, key 0 meaning no key) for entry,
 * the default standing in for a missing value. */
static NTSTATUS queryOne(PRTL_QUERY_REGISTRY_TABLE entry, WK_HKEY key, BOOLEAN haveKey, PVOID context)
{
    char name[WK_NAME_CHARS];
    PWSTR wideName;
    ULONG type, bytes, chars = wideLength(entry->Name);
    PUCHAR data = NULL;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    if (!wideToAnsiZ(entry->Name, chars, name, sizeof(name))) return STATUS_NAME_TOO_LONG;
    wideName = (PWSTR)entry->Name;
    if (haveKey) status = readValue(key, name, &type, &data, &bytes);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
        if (entry->Flags & RTL_QUERY_REGISTRY_REQUIRED) return status;
        if (entry->DefaultType == WK_REG_NONE) return STATUS_SUCCESS;
        type = entry->DefaultType;
        bytes = entry->DefaultLength;
        if (!bytes && entry->DefaultData) {
            if (type == WK_REG_SZ || type == WK_REG_EXPAND_SZ)
                bytes = (wideLength(entry->DefaultData) + 1) * sizeof(WCHAR);
            else if (type == WK_REG_MULTI_SZ) {
                PCWSTR p = entry->DefaultData;
                while (*p) p += wideLength(p) + 1;
                bytes = (ULONG)((p - (PCWSTR)entry->DefaultData) + 1) * sizeof(WCHAR);
            }
        }
        return hand(entry, wideName, type, entry->DefaultData, bytes, context);
    }
    if (!NT_SUCCESS(status)) return status;
    status = hand(entry, wideName, type, data, bytes, context);
    WkPoolFree(data);
    if (NT_SUCCESS(status) && (entry->Flags & RTL_QUERY_REGISTRY_DELETE)) WkPlatRegDeleteValue(key, name);
    return status;
}

/* Every value of key to entry's routine, in the platform's order. */
static NTSTATUS queryAll(PRTL_QUERY_REGISTRY_TABLE entry, WK_HKEY key, BOOLEAN haveKey, PVOID context)
{
    char name[WK_NAME_CHARS];
    WCHAR *wideName;
    ULONG index = 0;
    NTSTATUS status = STATUS_SUCCESS;
    if (entry->Flags & RTL_QUERY_REGISTRY_NOVALUE)
        return entry->QueryRoutine(NULL, WK_REG_NONE, NULL, 0, context, entry->EntryContext);
    if (!haveKey) return STATUS_SUCCESS;
    wideName = WkPoolAllocate(WK_NAME_CHARS * sizeof(WCHAR));
    if (!wideName) return STATUS_INSUFFICIENT_RESOURCES;
    for (;;) {
        ULONG type, bytes, i;
        PUCHAR data;
        status = valueNameAt(key, index, name);
        if (status == STATUS_NO_MORE_ENTRIES) { status = STATUS_SUCCESS; break; }
        if (!NT_SUCCESS(status)) break;
        status = readValue(key, name, &type, &data, &bytes);
        if (!NT_SUCCESS(status)) break;
        for (i = 0; name[i]; ++i) wideName[i] = (UCHAR)name[i];
        wideName[i] = 0;
        status = hand(entry, wideName, type, data, bytes, context);
        WkPoolFree(data);
        if (!NT_SUCCESS(status)) break;
        if (entry->Flags & RTL_QUERY_REGISTRY_DELETE) WkPlatRegDeleteValue(key, name);
        else ++index;
    }
    WkPoolFree(wideName);
    return status;
}

static NTSTATUS NTAPI wvRtlQueryRegistryValues(ULONG relativeTo, PCWSTR path,
    PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    PSTR sub = pathBuffer();
    WK_HKEY root, base = 0, current = 0;
    BOOLEAN baseOwned = FALSE, haveBase = FALSE, haveCurrent, currentOwned = FALSE;
    NTSTATUS status;
    (void)environment;
    if (!sub) return STATUS_INSUFFICIENT_RESOURCES;
    if (!table) { WkPoolFree(sub); return STATUS_INVALID_PARAMETER; }
    status = locate(relativeTo, path, sub, &root);
    if (NT_SUCCESS(status)) {
        status = openAt(root, sub, FALSE, &base, &baseOwned);
        haveBase = NT_SUCCESS(status);
        /* An optional key that is absent reads as a key with no values. */
        if (!haveBase && (relativeTo & RTL_REGISTRY_OPTIONAL)) status = STATUS_SUCCESS;
    }
    current = base;
    haveCurrent = haveBase;
    for (; NT_SUCCESS(status) && (table->QueryRoutine || table->Name); ++table) {
        if (table->Flags & (RTL_QUERY_REGISTRY_TOPKEY | RTL_QUERY_REGISTRY_SUBKEY)) {
            if (currentOwned) WkPlatRegCloseKey(current);
            currentOwned = FALSE;
            current = base;
            haveCurrent = haveBase;
            if ((table->Flags & RTL_QUERY_REGISTRY_SUBKEY) && table->Name) {
                char name[WK_NAME_CHARS];
                LONG error = WK_ERROR_FILE_NOT_FOUND;
                if (!wideToAnsiZ(table->Name, wideLength(table->Name), name, sizeof(name))) {
                    status = STATUS_NAME_TOO_LONG;
                    break;
                }
                if (haveBase) error = WkPlatRegOpenKey(base, name, &current);
                haveCurrent = currentOwned = error == WK_ERROR_SUCCESS;
                if (!haveCurrent && (table->Flags & RTL_QUERY_REGISTRY_REQUIRED)) {
                    status = fromWin32(error);
                    break;
                }
            }
            if (table->QueryRoutine) status = queryAll(table, current, haveCurrent, context);
            continue;
        }
        if (!table->Name) {
            if (table->QueryRoutine) status = queryAll(table, current, haveCurrent, context);
            continue;
        }
        status = queryOne(table, current, haveCurrent, context);
    }
    if (currentOwned) WkPlatRegCloseKey(current);
    if (baseOwned) WkPlatRegCloseKey(base);
    WkPoolFree(sub);
    return status;
}

/* ------------------------------------------------------------ strings */

static VOID NTAPI wvRtlInitString(PSTRING string, PCSZ text)
{
    USHORT n = 0;
    if (text) while (n < 0xfffe && text[n]) ++n;
    string->Buffer = (PCHAR)text;
    string->Length = n;
    string->MaximumLength = text ? n + 1 : 0;
}

static void terminateIfRoom(PUNICODE_STRING s)
{
    if (s->Length + sizeof(WCHAR) <= s->MaximumLength) s->Buffer[s->Length / sizeof(WCHAR)] = 0;
}

static VOID NTAPI wvRtlCopyUnicodeString(PUNICODE_STRING target, PCUNICODE_STRING source)
{
    USHORT n;
    if (!source || !source->Buffer) { target->Length = 0; return; }
    n = source->Length < target->MaximumLength ? source->Length : target->MaximumLength;
    copy(target->Buffer, source->Buffer, n);
    target->Length = n;
    terminateIfRoom(target);
}

static NTSTATUS appendWide(PUNICODE_STRING target, PCWSTR text, ULONG bytes)
{
    if (target->Length + bytes > target->MaximumLength) return STATUS_BUFFER_TOO_SMALL;
    copy((PUCHAR)target->Buffer + target->Length, text, bytes);
    target->Length = (USHORT)(target->Length + bytes);
    terminateIfRoom(target);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI wvRtlAppendUnicodeToString(PUNICODE_STRING target, PCWSTR text)
{
    return text ? appendWide(target, text, wideLength(text) * sizeof(WCHAR)) : STATUS_SUCCESS;
}

static NTSTATUS NTAPI wvRtlAppendUnicodeStringToString(PUNICODE_STRING target, PCUNICODE_STRING source)
{
    return source && source->Buffer ? appendWide(target, source->Buffer, source->Length) : STATUS_SUCCESS;
}

static NTSTATUS NTAPI wvRtlAnsiStringToUnicodeString(PUNICODE_STRING target, PCANSI_STRING source, BOOLEAN allocate)
{
    ULONG bytes = source->Length * sizeof(WCHAR), i;
    if (bytes + sizeof(WCHAR) > 0xfffe) return STATUS_INVALID_PARAMETER_2;
    if (allocate) {
        target->Buffer = WkPoolAllocate(bytes + sizeof(WCHAR));
        if (!target->Buffer) return STATUS_NO_MEMORY;
        target->MaximumLength = (USHORT)(bytes + sizeof(WCHAR));
    } else if (bytes > target->MaximumLength) {
        return STATUS_BUFFER_OVERFLOW;
    }
    for (i = 0; i < source->Length; ++i)
        target->Buffer[i] = (UCHAR)source->Buffer[i] <= 0x7f ? (UCHAR)source->Buffer[i] : '?';
    target->Length = (USHORT)bytes;
    terminateIfRoom(target);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI wvRtlUnicodeStringToAnsiString(PANSI_STRING target, PCUNICODE_STRING source, BOOLEAN allocate)
{
    ULONG chars = source->Length / sizeof(WCHAR), i;
    if (allocate) {
        target->Buffer = WkPoolAllocate(chars + 1);
        if (!target->Buffer) return STATUS_NO_MEMORY;
        target->MaximumLength = (USHORT)(chars + 1);
    } else if (chars > target->MaximumLength) {
        return STATUS_BUFFER_OVERFLOW;
    }
    for (i = 0; i < chars; ++i) {
        WCHAR c = source->Buffer[i];
        target->Buffer[i] = (CHAR)(c <= 0x7f ? c : '?');
    }
    target->Length = (USHORT)chars;
    if (chars < target->MaximumLength) target->Buffer[chars] = 0;
    return STATUS_SUCCESS;
}

static VOID NTAPI wvRtlFreeUnicodeString(PUNICODE_STRING s)
{
    if (s->Buffer) WkPoolFree(s->Buffer);
    s->Buffer = NULL;
    s->Length = s->MaximumLength = 0;
}

static VOID NTAPI wvRtlFreeAnsiString(PANSI_STRING s)
{
    if (s->Buffer) WkPoolFree(s->Buffer);
    s->Buffer = NULL;
    s->Length = s->MaximumLength = 0;
}

static NTSTATUS NTAPI wvRtlIntegerToUnicodeString(ULONG value, ULONG base, PUNICODE_STRING target)
{
    WCHAR digits[33];
    ULONG n = 0, i;
    if (!base) base = 10;
    if (base != 2 && base != 8 && base != 10 && base != 16) return STATUS_INVALID_PARAMETER;
    do {
        ULONG d = value % base;
        digits[n++] = (WCHAR)(d < 10 ? '0' + d : 'A' + d - 10);
        value /= base;
    } while (value);
    if (n * sizeof(WCHAR) > target->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (i = 0; i < n; ++i) target->Buffer[i] = digits[n - 1 - i];
    target->Length = (USHORT)(n * sizeof(WCHAR));
    terminateIfRoom(target);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI wvRtlUnicodeStringToInteger(PCUNICODE_STRING string, ULONG base, PULONG value)
{
    ULONG chars = string->Length / sizeof(WCHAR), i = 0, result = 0;
    BOOLEAN negative = FALSE;
    PCWSTR s = string->Buffer;
    if (base != 0 && base != 2 && base != 8 && base != 10 && base != 16) return STATUS_INVALID_PARAMETER;
    while (i < chars && (s[i] == ' ' || s[i] == '\t')) ++i;
    if (i < chars && (s[i] == '+' || s[i] == '-')) negative = s[i++] == '-';
    if (!base) {
        base = 10;
        if (i + 1 < chars && s[i] == '0') {
            WCHAR p = s[i + 1];
            if (p == 'x' || p == 'X') base = 16;
            else if (p == 'o' || p == 'O') base = 8;
            else if (p == 'b' || p == 'B') base = 2;
            if (base != 10) i += 2;
        }
    }
    for (; i < chars; ++i) {
        WCHAR c = s[i];
        ULONG d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        result = result * base + d;
    }
    *value = negative ? (ULONG)(0 - result) : result;
    return STATUS_SUCCESS;
}

static WCHAR NTAPI wvRtlUpcaseUnicodeChar(WCHAR c)
{
    if (c >= 'a' && c <= 'z') return (WCHAR)(c - 32);
    /* Latin-1's lower-case letters, all the code page reaches. */
    if (c >= 0xe0 && c <= 0xfe && c != 0xf7) return (WCHAR)(c - 32);
    if (c == 0xff) return 0x178;
    return c;
}

/* Each character as RtlUpcaseUnicodeChar folds it. An allocated target has
 * room for the terminator too where the counted string's limit leaves it, as
 * this file's other conversions give (a string of 0xFFFE bytes gets exactly
 * its length, unterminated), and is freed by RtlFreeUnicodeString; a target
 * given too short for the characters is refused. */
static NTSTATUS NTAPI wvRtlUpcaseUnicodeString(PUNICODE_STRING target, PCUNICODE_STRING source, BOOLEAN allocate)
{
    ULONG chars = source->Length / sizeof(WCHAR), i;
    if (allocate) {
        ULONG bytes = (ULONG)source->Length + sizeof(WCHAR) > 0xfffe ? source->Length : source->Length + sizeof(WCHAR);
        target->Buffer = WkPoolAllocate(bytes);
        if (!target->Buffer) return STATUS_NO_MEMORY;
        target->MaximumLength = (USHORT)bytes;
    } else if (source->Length > target->MaximumLength) {
        return STATUS_BUFFER_OVERFLOW;
    }
    for (i = 0; i < chars; ++i) target->Buffer[i] = wvRtlUpcaseUnicodeChar(source->Buffer[i]);
    target->Length = (USHORT)(chars * sizeof(WCHAR));
    terminateIfRoom(target);
    return STATUS_SUCCESS;
}

static LONG NTAPI wvRtlCompareUnicodeString(PCUNICODE_STRING a, PCUNICODE_STRING b, BOOLEAN caseInsensitive)
{
    ULONG na = a->Length / sizeof(WCHAR), nb = b->Length / sizeof(WCHAR), i;
    for (i = 0; i < na && i < nb; ++i) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (caseInsensitive) { x = wvRtlUpcaseUnicodeChar(x); y = wvRtlUpcaseUnicodeChar(y); }
        if (x != y) return (LONG)x - (LONG)y;
    }
    return (LONG)na - (LONG)nb;
}

static BOOLEAN NTAPI wvRtlEqualUnicodeString(PCUNICODE_STRING a, PCUNICODE_STRING b, BOOLEAN caseInsensitive)
{
    return a->Length == b->Length && !wvRtlCompareUnicodeString(a, b, caseInsensitive);
}

const WK_EXPORT WkRegistryExports[] = {
    { "RtlQueryRegistryValues", (PVOID)wvRtlQueryRegistryValues },
    { "RtlWriteRegistryValue", (PVOID)wvRtlWriteRegistryValue },
    { "RtlDeleteRegistryValue", (PVOID)wvRtlDeleteRegistryValue },
    { "RtlCheckRegistryKey", (PVOID)wvRtlCheckRegistryKey },
    { "RtlCreateRegistryKey", (PVOID)wvRtlCreateRegistryKey },
    { "ZwOpenKey", (PVOID)wvZwOpenKey },
    { "ZwCreateKey", (PVOID)wvZwCreateKey },
    { "ZwQueryValueKey", (PVOID)wvZwQueryValueKey },
    { "ZwSetValueKey", (PVOID)wvZwSetValueKey },
    { "ZwDeleteValueKey", (PVOID)wvZwDeleteValueKey },
    { "ZwQueryKey", (PVOID)wvZwQueryKey },
    { "ZwDeleteKey", (PVOID)wvZwDeleteKey },
    { "ZwEnumerateKey", (PVOID)wvZwEnumerateKey },
    { "ZwEnumerateValueKey", (PVOID)wvZwEnumerateValueKey },
    { "RtlInitString", (PVOID)wvRtlInitString },
    { "RtlCopyUnicodeString", (PVOID)wvRtlCopyUnicodeString },
    { "RtlAppendUnicodeToString", (PVOID)wvRtlAppendUnicodeToString },
    { "RtlAppendUnicodeStringToString", (PVOID)wvRtlAppendUnicodeStringToString },
    { "RtlAnsiStringToUnicodeString", (PVOID)wvRtlAnsiStringToUnicodeString },
    { "RtlUnicodeStringToAnsiString", (PVOID)wvRtlUnicodeStringToAnsiString },
    { "RtlFreeUnicodeString", (PVOID)wvRtlFreeUnicodeString },
    { "RtlFreeAnsiString", (PVOID)wvRtlFreeAnsiString },
    { "RtlIntegerToUnicodeString", (PVOID)wvRtlIntegerToUnicodeString },
    { "RtlUnicodeStringToInteger", (PVOID)wvRtlUnicodeStringToInteger },
    { "RtlCompareUnicodeString", (PVOID)wvRtlCompareUnicodeString },
    { "RtlEqualUnicodeString", (PVOID)wvRtlEqualUnicodeString },
    { "RtlUpcaseUnicodeChar", (PVOID)wvRtlUpcaseUnicodeChar },
    { "RtlUpcaseUnicodeString", (PVOID)wvRtlUpcaseUnicodeString },
    { NULL, NULL }
};
