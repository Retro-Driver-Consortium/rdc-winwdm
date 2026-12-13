/* The registry and the string routines for hosted drivers (design record
 * 0004, section 3.8): NT's registry calls over the platform's registry,
 * which on Windows 95 is the VMM registry with ANSI names and strings.
 *
 * NT paths name keys from \Registry\Machine and \Registry\User; the
 * platform's roots are HKEY_LOCAL_MACHINE and HKEY_USERS. Windows 95
 * converts registry names, and the string data of REG_SZ, REG_EXPAND_SZ
 * and REG_MULTI_SZ values, using IFSMgr's Windows ANSI character set.
 * The generic ASCII helpers retain their own conversion rules.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "vxd_host.h"
#include "wdmdpfilter.h"
#include "vxd_plat31.h"
#include "wdmrtl.h"

/* IFSMgr STORAGE.DOC and IFS.H: byte lengths and EDX:EAX flags/length. */
ULONGLONG WK_CDECL WkIfsUniToBcs(PSTR target, PCWSTR source, ULONG bytes, ULONG limit, ULONG charSet);
ULONGLONG WK_CDECL WkIfsBcsToUni(PWSTR target, PCSTR source, ULONG bytes, ULONG charSet);

#define WK_BCS_WANSI 0
#define WK_BCS_LOSS 1
#define WK_BCS_TRUNCATE 2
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
    case WK_ERROR_FILE_NOT_FOUND:
    case WK_ERROR_PATH_NOT_FOUND: return STATUS_OBJECT_NAME_NOT_FOUND;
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
        if (source[i] > 0x7f) return FALSE;    /* Generic ASCII helper. */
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

static BOOLEAN sameBytes(PCSTR a, ULONG aBytes, PCSTR b, ULONG bBytes);

/* How many bytes of s an ASCII prefix (the \\Registry roots) covers, when
 * it ends at a separator: component by component, A-Z folded. An extended
 * component never equals an ASCII one, so no decoder is needed. Key and
 * value names are compared by canonical identity (foldComponent). */
static ULONG matchRoot(PCSTR s, PCSTR prefix)
{
    ULONG n = 0, m = 0;
    if (!prefix[0]) return 0;
    for (;;) {
        ULONG a = 0, b = 0;
        while (s[n + a] && s[n + a] != '\\') ++a;
        while (prefix[m + b] && prefix[m + b] != '\\') ++b;
        if (!sameBytes(s + n, a, prefix + m, b)) return 0;
        n += a;
        m += b;
        if (!prefix[m]) return n;
        if (s[n] != '\\') return 0;
        ++n;
        ++m;
    }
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

static NTSTATUS narrowRegistryName(PCWSTR text, ULONG chars, PSTR target, ULONG capacity,
    BOOLEAN path)
{
    ULONG i, separators = 0, encodedSeparators = 0, length;
    BOOLEAN extended = FALSE;
    ULONGLONG converted;
    if (chars >= capacity) return STATUS_NAME_TOO_LONG;
    for (i = 0; i < chars; ++i) {
        if (!text[i]) return STATUS_OBJECT_NAME_INVALID;
        if (text[i] > 0x7f) extended = TRUE;
        if (text[i] == '\\') ++separators;
    }
    if (!extended)
        return wideToAnsiZ(text, chars, target, capacity) ? STATUS_SUCCESS : STATUS_NAME_TOO_LONG;
    /* 98 and Me: no decoder, so an extended key path has no canonical
     * identity; a value name keeps its earlier answer. */
    if (!WkPlat31IsWindows95()) return path ? STATUS_UNMAPPABLE_CHARACTER : STATUS_NAME_TOO_LONG;
    converted = WkIfsUniToBcs(target, text, chars * sizeof(WCHAR), capacity - 1, WK_BCS_WANSI);
    length = (ULONG)converted;
    if ((converted >> 32) & WK_BCS_TRUNCATE) return STATUS_NAME_TOO_LONG;
    if ((converted >> 32) || !length || length >= capacity) return STATUS_UNMAPPABLE_CHARACTER;
    for (i = 0; i < length; ++i) {
        if (!target[i]) return STATUS_UNMAPPABLE_CHARACTER;
        if (target[i] == '\\') ++encodedSeparators;
    }
    /* The VMM path bookkeeping scans ANSI separators byte by byte. */
    if (path && separators != encodedSeparators) return STATUS_UNMAPPABLE_CHARACTER;
    target[length] = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS widenRegistryBytes(PCSTR name, ULONG bytes, PWSTR target, ULONG *chars)
{
    ULONG i;
    BOOLEAN extended = FALSE;
    ULONGLONG converted;
    for (i = 0; i < bytes; ++i)
        if ((UCHAR)name[i] > 0x7f) extended = TRUE;
    if (extended && WkPlat31IsWindows95()) {
        converted = WkIfsBcsToUni(target, name, bytes, WK_BCS_WANSI);
        if ((converted >> 32) || !(ULONG)converted || (ULONG)converted > bytes * sizeof(WCHAR) ||
            (ULONG)converted % sizeof(WCHAR))
            return STATUS_UNMAPPABLE_CHARACTER;
        *chars = (ULONG)converted / sizeof(WCHAR);
        return STATUS_SUCCESS;
    }
    for (i = 0; i < bytes; ++i) target[i] = (UCHAR)name[i];
    *chars = bytes;
    return STATUS_SUCCESS;
}

static NTSTATUS widenRegistryName(PCSTR name, PWSTR target, ULONG *chars)
{
    ULONG bytes = 0;
    while (name[bytes]) ++bytes;
    return widenRegistryBytes(name, bytes, target, chars);
}

typedef WCHAR (NTAPI *REG_UPCASE)(WCHAR);

/* Two components by their bytes: ASCII alone folds A-Z, anything else
 * compares exactly. No decoder runs. */
static BOOLEAN sameBytes(PCSTR a, ULONG aBytes, PCSTR b, ULONG bBytes)
{
    ULONG i;
    BOOLEAN extended = FALSE;
    if (aBytes != bBytes) return FALSE;
    for (i = 0; i < aBytes; ++i) if ((UCHAR)a[i] > 0x7f || (UCHAR)b[i] > 0x7f) extended = TRUE;
    for (i = 0; i < aBytes; ++i)
        if (extended ? a[i] != b[i] : lowerA((UCHAR)a[i]) != lowerA((UCHAR)b[i])) return FALSE;
    return TRUE;
}

static ULONG nameBytes(PCSTR s) { ULONG n = 0; while (s[n]) ++n; return n; }

static PVOID regAlloc(SIZE_T bytes) { return WkPoolAllocate(bytes); }
static VOID regFree(PVOID block) { WkPoolFree(block); }

static BOOLEAN isExtended(PCSTR name, ULONG bytes)
{
    ULONG i;
    for (i = 0; i < bytes; ++i) if ((UCHAR)name[i] > 0x7f) return TRUE;
    return FALSE;
}

/* One name's canonical form (a component or a value name, n bytes, no
 * terminator written): ASCII folds A-Z to upper case; an extended name is
 * decoded and folded with RtlUpcaseUnicodeChar, one retry covering a
 * transient decoder failure. Without the decoder (98 and Me) the native
 * registry's rule for an extended name is not known here, so it has no
 * canonical form; neither has a name that still cannot be decoded. */
static NTSTATUS foldComponent(PCSTR name, ULONG n, PWSTR out, PULONG chars)
{
    REG_UPCASE upcase;
    ULONG i;
    if (!isExtended(name, n)) {
        for (i = 0; i < n; ++i) {
            UCHAR c = (UCHAR)name[i];
            out[i] = (WCHAR)(c >= 'a' && c <= 'z' ? c - 32 : c);
        }
        *chars = n;
        return STATUS_SUCCESS;
    }
    upcase = WkPlat31IsWindows95() ? (REG_UPCASE)WkRtl95UnicodeLookup("RtlUpcaseUnicodeChar", FALSE) : NULL;
    if (!upcase) return STATUS_UNMAPPABLE_CHARACTER;
    if (!NT_SUCCESS(widenRegistryBytes(name, n, out, chars)) &&
        !NT_SUCCESS(widenRegistryBytes(name, n, out, chars)))
        return STATUS_UNMAPPABLE_CHARACTER;
    for (i = 0; i < *chars; ++i) out[i] = upcase(out[i]);
    return STATUS_SUCCESS;
}

/* A key's canonical identity, made before the key is opened or created,
 * where decoding may run, so that the open list is matched under its lock
 * by these identities alone: each path component's folded form,
 * zero-terminated (at most 2 * length + 1 characters in all), each made by
 * foldComponent. A path with a component that has no canonical form has
 * no identity and is refused. */
static NTSTATUS foldIdentity(PCSTR path, ULONG length, PWSTR identity, PULONG total)
{
    ULONG at = 0, out = 0;
    for (;;) {
        ULONG n = 0, chars = 0;
        NTSTATUS status;
        while (at + n < length && path[at + n] != '\\') ++n;
        status = foldComponent(path + at, n, identity + out, &chars);
        if (!NT_SUCCESS(status)) return status;
        out += chars;
        identity[out++] = 0;
        at += n;
        if (at >= length) break;
        ++at;
    }
    *total = out;
    return STATUS_SUCCESS;
}

/* On Windows 95 an ANSI path's separators are those it decodes to: a 0x5C
 * trail byte inside a double-byte character is refused, as
 * narrowRegistryName refuses it for a Unicode path. */
static NTSTATUS checkAnsiSeparators(PCSTR path, ULONG length)
{
    ULONG i, chars, bytesSeparators = 0, decodedSeparators = 0;
    BOOLEAN extended = FALSE;
    PWSTR wide;
    NTSTATUS status;
    for (i = 0; i < length; ++i) {
        if ((UCHAR)path[i] > 0x7f) extended = TRUE;
        if (path[i] == '\\') ++bytesSeparators;
    }
    if (!extended || !WkPlat31IsWindows95()) return STATUS_SUCCESS;
    wide = regAlloc((length + 1) * sizeof(WCHAR));
    if (!wide) return STATUS_INSUFFICIENT_RESOURCES;
    status = widenRegistryBytes(path, length, wide, &chars);
    if (!NT_SUCCESS(status)) status = widenRegistryBytes(path, length, wide, &chars);
    if (NT_SUCCESS(status)) {
        for (i = 0; i < chars; ++i) if (wide[i] == '\\') ++decodedSeparators;
        if (decodedSeparators != bytesSeparators) status = STATUS_UNMAPPABLE_CHARACTER;
    } else status = STATUS_UNMAPPABLE_CHARACTER;
    regFree(wide);
    return status;
}

typedef struct _WK_VOLATILE_VALUE {
    struct _WK_VOLATILE_VALUE *Next;
    ULONG Type, Bytes;
    PSTR Name;
    PCWSTR Identity;                   /* canonical form of Name (foldComponent) */
    ULONG IdentityChars;
    UCHAR Data[1];
} WK_VOLATILE_VALUE;

typedef struct _WK_VOLATILE_KEY {
    struct _WK_VOLATILE_KEY *Next, *Parent, *Children;
    WK_VOLATILE_VALUE *Values;
    WK_HKEY Root;
    PCWSTR Identity;                   /* canonical identity of Path (foldIdentity) */
    ULONG IdentityChars;
    char Path[1];
} WK_VOLATILE_KEY;

/* Each open record owns its native handle or points to a node in the
 * overlay. Deleted records remain referenceable until their last close. */
typedef struct _WK_KEY {
    struct _WK_KEY *Next;
    WK_HKEY Key, Root;
    WK_VOLATILE_KEY *Overlay;
    PCSTR Path;
    PCWSTR Identity;                   /* canonical folded components (foldIdentity) */
    ULONG IdentityChars;
    BOOLEAN Deleted;
    WORK_QUEUE_ITEM Later;
} WK_KEY;
static WK_KEY *openKeys;
static WK_VOLATILE_KEY *overlayRoots;

static ULONG regLock(VOID) { return WkPlatDisable(); }
static VOID regUnlock(ULONG token) { WkPlatRestore(token); }
static VOID regPause(VOID)
{
    KEVENT event; LARGE_INTEGER delay; delay.QuadPart = -10000;
    WvKeInitializeEvent(&event, NotificationEvent, FALSE);
    WvKeWaitForSingleObject(&event, Executive, 0, FALSE, &delay);
}
#include "wdmregcb.h"

/* Registry operations run at PASSIVE_LEVEL. The busy flag serializes
 * namespace and value changes with queries without masking interrupts
 * across VMM calls. The handle table and open list use regLock. */
static BOOLEAN registryBusy;

static VOID enterRegistry(VOID)
{
    ULONG token;
    for (;;) {
        token = regLock();
        if (!registryBusy) {
            registryBusy = TRUE;
            regUnlock(token);
            return;
        }
        regUnlock(token);
        regPause();
    }
}

static VOID leaveRegistry(VOID)
{
    ULONG token = regLock();
    registryBusy = FALSE;
    regUnlock(token);
}

static NTSTATUS recordOfHandle(HANDLE handle, WK_KEY **record)
{
    PVOID object;
    NTSTATUS status;
    *record = NULL;
    status = WkHandleReferenceObject(handle, WK_HANDLE_KEY, 0, &object, NULL);
    if (!NT_SUCCESS(status)) return status;
    if (((WK_KEY *)object)->Deleted) {
        WkObjectDereference(object);
        return STATUS_KEY_DELETED;
    }
    *record = object;
    return STATUS_SUCCESS;
}

/* Registry generic mapping from the DDK's KEY_* masks. */
static ACCESS_MASK keyAccess(ACCESS_MASK access)
{
    ACCESS_MASK granted = access & ~(GENERIC_READ | GENERIC_WRITE | GENERIC_EXECUTE | GENERIC_ALL | MAXIMUM_ALLOWED);
    if (access & GENERIC_READ) granted |= KEY_READ;
    if (access & GENERIC_WRITE) granted |= KEY_WRITE;
    if (access & GENERIC_EXECUTE) granted |= KEY_EXECUTE;
    if (access & (GENERIC_ALL | MAXIMUM_ALLOWED)) granted |= KEY_ALL_ACCESS;
    return granted;
}

static VOID NTAPI closeKeyLater(PVOID context)
{
    WkObjectDereference(context);
}

static VOID releaseKey(PVOID object)
{
    WK_KEY *key = object;
    if (!key->Key) return;
    if (WkIrql == PASSIVE_LEVEL) {
        WkPlatRegCloseKey(key->Key);
        return;
    }
    /* The work item and its native handle stay with the pinned record. */
    WkObjectReference(key);
    zero(&key->Later, sizeof(key->Later));
    key->Later.WorkerRoutine = closeKeyLater;
    key->Later.Parameter = key;
    WvExQueueWorkItem(&key->Later, DelayedWorkQueue);
}

static NTSTATUS handleOf(WK_HKEY key, WK_HKEY root, PCSTR path,
    WK_VOLATILE_KEY *overlay, ACCESS_MASK access, PCWSTR identity, ULONG identityChars, PHANDLE handle)
{
    ULONG length = 0, token, pathBytes;
    WK_KEY *record;
    while (path[length]) ++length;
    pathBytes = (length + 2) & ~1UL;
    record = WkObjectCreate(sizeof(*record) + pathBytes + identityChars * sizeof(WCHAR),
        WK_OBJECT_KEY, releaseKey);
    if (record) {
        record->Key = key;
        record->Root = root;
        record->Overlay = overlay;
        record->Deleted = FALSE;
        while (length && path[length - 1] == '\\') --length;
        record->Path = (PSTR)(record + 1);
        copy((PSTR)record->Path, path, length);
        ((PSTR)record->Path)[length] = 0;
        record->Identity = (PCWSTR)((PUCHAR)(record + 1) + pathBytes);
        record->IdentityChars = identityChars;
        copy((PWSTR)record->Identity, identity, identityChars * sizeof(WCHAR));
        token = regLock();
        *handle = WkHandleCreateAccess(WK_HANDLE_KEY, (ULONG_PTR)record, keyAccess(access));
        if (*handle) {
            record->Next = openKeys;
            openKeys = record;
        }
        regUnlock(token);
        if (*handle) return STATUS_SUCCESS;
        WkObjectDereference(record);
    } else if (key) WkPlatRegCloseKey(key);
    return STATUS_INSUFFICIENT_RESOURCES;
}

VOID WkRegCloseKey(ULONG_PTR value)
{
    WK_KEY *record = (WK_KEY *)value, **link;
    ULONG token = regLock();
    for (link = &openKeys; *link && *link != record; link = &(*link)->Next) ;
    if (*link) *link = record->Next;
    else record = NULL;
    regUnlock(token);
    if (!record) return;
    { WK_REG_OBJECT information = { record }; regNotify(14, &information); }
    WkObjectDereference(record);
}

/* OBJECT_ATTRIBUTES: a name relative to RootDirectory, or absolute. */
static NTSTATUS locateAttributes(POBJECT_ATTRIBUTES attributes, PSTR buffer, WK_HKEY *root, WK_KEY **parent)
{
    NTSTATUS status;
    PCUNICODE_STRING name;
    buffer[0] = 0;
    *parent = NULL;
    if (!attributes) return STATUS_INVALID_PARAMETER;
    name = attributes->ObjectName;
    if (attributes->RootDirectory) {
        PCWSTR text = name && name->Buffer ? name->Buffer : NULL;
        ULONG chars = text ? name->Length / sizeof(WCHAR) : 0;
        status = recordOfHandle(attributes->RootDirectory, parent);
        if (!NT_SUCCESS(status)) return status;
        *root = (*parent)->Root;
        while (chars && *text == '\\') ++text, --chars;
        status = narrowRegistryName(text, chars, buffer, WK_PATH_BYTES, TRUE);
        if (!NT_SUCCESS(status)) {
            /* No caller owns the pin when the name is refused. */
            WkObjectDereference(*parent);
            *parent = NULL;
        }
        return status;
    }
    if (!name || !name->Buffer) return STATUS_OBJECT_NAME_INVALID;
    status = narrowRegistryName(name->Buffer, name->Length / sizeof(WCHAR), buffer, WK_PATH_BYTES, TRUE);
    return NT_SUCCESS(status) ? splitAbsolute(buffer, root) : status;
}

static PSTR pathBuffer(void) { return WkPoolAllocate(WK_PATH_BYTES); }

/* ------------------------------------------------------------- values */

/* String data of REG_SZ, REG_EXPAND_SZ and REG_MULTI_SZ on Windows 95, in
 * the system ANSI code page through UniToBCS and BCSToUni (Windows 95 DDK
 * IFS.H and DDPR.HLP). These are pageable conversions over flat buffers,
 * so they run only in a PASSIVE_LEVEL caller's context; elsewhere, and on
 * 98 and Me, data beyond ASCII is refused as before. */
static BOOLEAN canConvertData(VOID)
{
    return WkPlat31IsWindows95() && WkIrql == PASSIVE_LEVEL;
}

static NTSTATUS dataToAnsi(PCWSTR source, ULONG chars, PSTR target, ULONG capacity,
    PULONG written)
{
    ULONG in = 0, out = 0;
    if (chars > capacity) return STATUS_NAME_TOO_LONG;
    while (in < chars) {
        char mapped[64];
        ULONGLONG result;
        ULONG n, count, flags;
        if (source[in] <= 0x7f) {
            if (out == capacity) return STATUS_NAME_TOO_LONG;
            target[out++] = (char)source[in++];
            continue;
        }
        if (!canConvertData()) return STATUS_UNMAPPABLE_CHARACTER;
        /* UniToBCS stops at NUL and some versions omit MAP_FLAG_TRUNCATE.
         * Give it room for two bytes per WCHAR, then check caller space. */
        for (n = 1; n < sizeof(mapped) / 2 && n < chars - in && source[in + n]; ++n) ;
        result = WkIfsUniToBcs(mapped, source + in, n * sizeof(WCHAR), sizeof(mapped), WK_BCS_WANSI);
        count = (ULONG)result;
        flags = (ULONG)(result >> 32);
        /* A character with no ANSI form takes the code page's default
         * character, as the data of NT's own conversion does. */
        if ((flags & ~(ULONG)WK_BCS_LOSS) || count < n || count > 2 * n)
            return STATUS_UNMAPPABLE_CHARACTER;
        if (count > capacity - out) return STATUS_NAME_TOO_LONG;
        copy(target + out, mapped, count);
        in += n;
        out += count;
    }
    *written = out;
    return STATUS_SUCCESS;
}

/* The caller provides one WCHAR per ANSI byte. NULs stay outside service
 * calls so a malformed DBCS lead byte cannot consume a string separator. */
static NTSTATUS dataToUnicode(PCSTR source, ULONG count, PWSTR target, PULONG written)
{
    ULONG in = 0, out = 0;
    while (in < count) {
        ULONGLONG result;
        ULONG n, bytes;
        if ((UCHAR)source[in] <= 0x7f) {
            target[out++] = (UCHAR)source[in++];
            continue;
        }
        if (!canConvertData()) return STATUS_UNMAPPABLE_CHARACTER;
        for (n = 1; n < count - in && source[in + n]; ++n) ;
        result = WkIfsBcsToUni(target + out, source + in, n, WK_BCS_WANSI);
        bytes = (ULONG)result;
        if ((result >> 32) || !bytes || bytes % sizeof(WCHAR) || bytes / sizeof(WCHAR) > n)
            return STATUS_UNMAPPABLE_CHARACTER;
        in += n;
        out += bytes / sizeof(WCHAR);
    }
    *written = out * sizeof(WCHAR);
    return STATUS_SUCCESS;
}

/* A value as NT callers see it: strings in Unicode with their terminators.
 * *data is pool the caller frees. */
static NTSTATUS readValue(WK_HKEY key, PCSTR name, PULONG type, PUCHAR *data, PULONG bytes, BOOLEAN strict)
{
    ULONG size = 0, t = 0, out, written;
    PUCHAR raw;
    PWSTR wide;
    NTSTATUS status;
    LONG error = WkPlatRegQueryValue(key, name, &t, NULL, &size);
    if (error != WK_ERROR_SUCCESS && error != WK_ERROR_MORE_DATA) return fromWin32(error);
    if (strict && (t != WK_REG_SZ || !size || size > 0xfffeUL)) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (size > 0xfffffffdUL) return STATUS_INSUFFICIENT_RESOURCES;
    raw = WkPoolAllocate(size + 2);
    if (!raw) return STATUS_INSUFFICIENT_RESOURCES;
    error = WkPlatRegQueryValue(key, name, &t, raw, &size);
    if (error != WK_ERROR_SUCCESS) { WkPoolFree(raw); return fromWin32(error); }
    if (strict && (t != WK_REG_SZ || !size || !raw[0] || raw[size - 1])) {
        WkPoolFree(raw);
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    *type = t;
    if (!isString(t)) { *data = raw; *bytes = size; return STATUS_SUCCESS; }
    /* Readers of NT strings rely on the terminators the data may lack. */
    out = size;
    if (!out || raw[out - 1]) raw[out++] = 0;
    if (t == WK_REG_MULTI_SZ && (out < 2 || raw[out - 2])) raw[out++] = 0;
    if (out > 0xffffffffUL / sizeof(WCHAR)) { WkPoolFree(raw); return STATUS_INSUFFICIENT_RESOURCES; }
    wide = WkPoolAllocate(out * sizeof(WCHAR));
    if (!wide) { WkPoolFree(raw); return STATUS_INSUFFICIENT_RESOURCES; }
    status = dataToUnicode((PCSTR)raw, out, wide, &written);
    WkPoolFree(raw);
    if (!NT_SUCCESS(status)) { WkPoolFree(wide); return status; }
    *data = (PUCHAR)wide;
    *bytes = written;
    return STATUS_SUCCESS;
}

/* Record 0119: the adapter name requires a native terminated REG_SZ.
 * Keep the general registry reader's string normalization for other calls. */
NTSTATUS WkRegReadInstanceString(WK_HKEY key, PCSTR name, ULONG length, PVOID buffer, PULONG result)
{
    ULONG type, bytes;
    PUCHAR data;
    NTSTATUS status = readValue(key, name, &type, &data, &bytes, TRUE);
    if (!NT_SUCCESS(status)) return status;
    *result = bytes;
    if (bytes > length) status = STATUS_BUFFER_TOO_SMALL;
    else copy(buffer, data, bytes);
    WkPoolFree(data);
    return status;
}

static void readDebugFilter(void *context, const char *name, volatile ULONG *mask)
{
    WK_HKEY key = *(const WK_HKEY *)context;
    ULONG type, size = 4;
    UCHAR local[4], *data = local;
    LONG error = WkPlatRegQueryValue(key, name, &type, data, &size);
    if (error == WK_ERROR_MORE_DATA && size > sizeof(local)) {
        data = WkPoolAllocate(size);
        if (!data) return;
        error = WkPlatRegQueryValue(key, name, &type, data, &size);
    }
    if (error == WK_ERROR_SUCCESS) wkDpCopyValue(mask, data, size);
    if (data != local) WkPoolFree(data);
}

VOID WkVxdInitDebugFilters(VOID)
{
    WK_HKEY key;
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WK_DP_KEY, &key) == WK_ERROR_SUCCESS) {
        WkVxdLoadDebugFilters(&key, readDebugFilter);
        WkPlatRegCloseKey(key);
    }
}

static NTSTATUS writeValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    ULONG chars, written, capacity;
    PSTR narrow;
    LONG error;
    NTSTATUS status;
    if (!isString(type)) return fromWin32(WkPlatRegSetValue(key, name, type, data, bytes));
    chars = bytes / sizeof(WCHAR);
    capacity = chars * sizeof(WCHAR);
    narrow = WkPoolAllocate(capacity ? capacity : 1);
    if (!narrow) return STATUS_INSUFFICIENT_RESOURCES;
    status = dataToAnsi((PCWSTR)data, chars, narrow, capacity, &written);
    if (!NT_SUCCESS(status)) { WkPoolFree(narrow); return status; }
    error = WkPlatRegSetValue(key, name, type, narrow, written);
    WkPoolFree(narrow);
    return fromWin32(error);
}

static NTSTATUS nameOf(PCUNICODE_STRING name, PSTR target)
{
    if (!name || !name->Length) { target[0] = 0; return STATUS_SUCCESS; }
    /* A malformed counted name would address a different ANSI value. */
    if (!name->Buffer || name->Length % sizeof(WCHAR)) return STATUS_OBJECT_NAME_INVALID;
    return narrowRegistryName(name->Buffer, name->Length / sizeof(WCHAR), target, WK_NAME_CHARS, FALSE);
}

/* ----------------------------------------------------------- overlay */

/* Class B on Windows 95: volatile keys belong to this boot's WINWDM
 * namespace. The native registry and REGEDIT cannot see them. */
static BOOLEAN identityPrefix(const WK_VOLATILE_KEY *key, PCWSTR identity, ULONG chars)
{
    ULONG i;
    if (key->IdentityChars > chars) return FALSE;
    for (i = 0; i < key->IdentityChars; ++i) if (key->Identity[i] != identity[i]) return FALSE;
    return TRUE;
}

/* The deepest overlay key whose canonical identity begins the caller's,
 * the caller's own key when exact. No decoder runs. */
static WK_VOLATILE_KEY *findOverlay(WK_HKEY root, PCWSTR identity, ULONG chars, BOOLEAN exact)
{
    WK_VOLATILE_KEY *key = overlayRoots;
    while (key) {
        if (key->Root == root && identityPrefix(key, identity, chars)) {
            WK_VOLATILE_KEY *child;
            if (key->IdentityChars == chars) return key;
            for (child = key->Children; child; child = child->Next)
                if (identityPrefix(child, identity, chars)) break;
            if (!child) return exact ? NULL : key;
            key = child;
        } else key = key->Next;
    }
    return NULL;
}

static WK_VOLATILE_KEY *addOverlay(WK_HKEY root, PCSTR path, ULONG length, WK_VOLATILE_KEY *parent,
    PCWSTR identity, ULONG identityChars)
{
    WK_VOLATILE_KEY **siblings = parent ? &parent->Children : &overlayRoots;
    ULONG pathBytes = (length + 2) & ~1UL;
    WK_VOLATILE_KEY *key = regAlloc(sizeof(*key) + pathBytes + identityChars * sizeof(WCHAR));
    if (key) {
        key->Identity = (PCWSTR)((PUCHAR)key->Path + pathBytes);
        key->IdentityChars = identityChars;
        copy((PWSTR)key->Identity, identity, identityChars * sizeof(WCHAR));
        key->Root = root;
        key->Parent = parent;
        key->Children = NULL;
        key->Values = NULL;
        copy(key->Path, path, length + 1);
        key->Next = *siblings;
        *siblings = key;
    }
    return key;
}

static VOID removeOverlay(WK_VOLATILE_KEY *key)
{
    WK_VOLATILE_KEY **link = key->Parent ? &key->Parent->Children : &overlayRoots;
    while (*link != key) link = &(*link)->Next;
    *link = key->Next;
    while (key->Values) {
        WK_VOLATILE_VALUE *value = key->Values;
        key->Values = value->Next;
        regFree(value);
    }
    regFree(key);
}

static PCSTR leafName(PCSTR path)
{
    PCSTR leaf = path;
    for (; *path; ++path) if (*path == '\\') leaf = path + 1;
    return leaf;
}

/* --------------------------------------------------------- Zw calls */

static VOID normalizePath(PSTR path)
{
    ULONG i, used;
    /* The VMM treats redundant path separators as a single separator. */
    for (i = used = 0; path[i]; ++i)
        if (path[i] != '\\' || (used && path[used - 1] != '\\')) path[used++] = path[i];
    if (used && path[used - 1] == '\\') --used;
    path[used] = 0;
}

static NTSTATUS openPathAs(PHANDLE result, ACCESS_MASK access, WK_HKEY root, PSTR path,
    BOOLEAN create, BOOLEAN volatileKey, BOOLEAN checkParent, PULONG disposition,
    PCWSTR identity, ULONG identityChars)
{
    WK_HKEY key = 0, nativeParent = 0;
    WK_VOLATILE_KEY *overlay = findOverlay(root, identity, identityChars, FALSE), *parent = NULL;
    ULONG created = REG_OPENED_EXISTING_KEY, length = 0, parentChars = 0;
    NTSTATUS status;
    PSTR leaf = (PSTR)leafName(path);
    /* The parent's identity is the caller's without its last component. */
    if (identityChars >= 2) {
        parentChars = identityChars - 1;
        while (parentChars && identity[parentChars - 1]) --parentChars;
    }
    if (overlay && overlay->IdentityChars == identityChars) {
        if (create && !volatileKey && overlay->Parent) return STATUS_CHILD_MUST_BE_VOLATILE;
        status = STATUS_SUCCESS;
    } else {
        if (overlay) status = STATUS_OBJECT_NAME_NOT_FOUND;
        else {
            status = fromWin32(WkPlatRegOpenKey(root, path, &key));
            if (NT_SUCCESS(status) && volatileKey) {
                WkPlatRegCloseKey(key);
                return STATUS_OBJECT_NAME_COLLISION;
            }
        }
        if (status == STATUS_OBJECT_NAME_NOT_FOUND && create) {
            if (leaf != path && (overlay || checkParent)) {
                leaf[-1] = 0;
                if (overlay) {
                    /* The first lookup's match is the parent when it is exact. */
                    parent = overlay->IdentityChars == parentChars ? overlay : NULL;
                    status = parent ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
                } else status = fromWin32(WkPlatRegOpenKey(root, path, &nativeParent));
                leaf[-1] = '\\';
            } else status = STATUS_SUCCESS;
            if (!NT_SUCCESS(status)) return status;
            if (parent && !volatileKey) return STATUS_CHILD_MUST_BE_VOLATILE;
            if (volatileKey) {
                /* A component enumeration cannot return is not created. */
                while (leaf[length]) ++length;
                if (length >= WK_NAME_CHARS) {
                    if (nativeParent) WkPlatRegCloseKey(nativeParent);
                    return STATUS_NAME_TOO_LONG;
                }
                length = 0;
                while (path[length]) ++length;
                overlay = addOverlay(root, path, length, parent, identity, identityChars);
                key = 0;
                if (!overlay) status = STATUS_INSUFFICIENT_RESOURCES;
            } else status = fromWin32(WkPlatRegCreateKey(nativeParent ? nativeParent : root,
                                                        nativeParent ? leaf : path, &key));
            if (nativeParent) WkPlatRegCloseKey(nativeParent);
            created = REG_CREATED_NEW_KEY;
        }
    }
    if (!NT_SUCCESS(status)) return status;
    status = handleOf(key, root, overlay ? overlay->Path : path, overlay, access, identity, identityChars, result);
    if (NT_SUCCESS(status)) {
        if (disposition) *disposition = created;
    } else if (overlay && created == REG_CREATED_NEW_KEY) removeOverlay(overlay);
    return status;
}

/* No key is opened or created for a path without a canonical identity. */
static NTSTATUS openPath(PHANDLE result, ACCESS_MASK access, WK_HKEY root, PSTR path,
    BOOLEAN create, BOOLEAN volatileKey, BOOLEAN checkParent, PULONG disposition)
{
    ULONG length = nameBytes(path), chars;
    PWSTR identity = regAlloc((2 * length + 2) * sizeof(WCHAR));
    NTSTATUS status;
    if (!identity) return STATUS_INSUFFICIENT_RESOURCES;
    status = foldIdentity(path, length, identity, &chars);
    if (NT_SUCCESS(status))
        status = openPathAs(result, access, root, path, create, volatileKey, checkParent, disposition,
            identity, chars);
    regFree(identity);
    return status;
}

static NTSTATUS openKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    BOOLEAN create, BOOLEAN volatileKey, PULONG disposition)
{
    PSTR path;
    WK_HKEY root;
    WK_KEY *parent;
    ULONG length = 0, i, used;
    NTSTATUS status;
    if (!result) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    path = pathBuffer();
    if (!path) return STATUS_INSUFFICIENT_RESOURCES;
    enterRegistry();
    status = locateAttributes(attributes, path, &root, &parent);
    if (NT_SUCCESS(status) && parent) {
        while (parent->Path[length]) ++length;
        for (i = 0; path[i]; ++i) ;
        if (length && i) {
            if (length + i + 2 > WK_PATH_BYTES) status = STATUS_NAME_TOO_LONG;
            else {
                for (used = i + 1; used; --used) path[length + used] = path[used - 1];
                copy(path, parent->Path, length);
                path[length] = '\\';
            }
        } else if (length) {
            if (length >= WK_PATH_BYTES) status = STATUS_NAME_TOO_LONG;
            else copy(path, parent->Path, length + 1);
        }
    }
    if (NT_SUCCESS(status)) {
        normalizePath(path);
        status = openPath(result, access, root, path, create, volatileKey, TRUE, disposition);
    }
    if (parent) WkObjectDereference(parent);
    leaveRegistry();
    regFree(path);
    return status;
}

static NTSTATUS NTAPI rawZwOpenKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    return openKey(result, access, attributes, FALSE, FALSE, NULL);
}

static NTSTATUS NTAPI rawZwCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    ULONG titleIndex, PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    (void)titleIndex; (void)className; /* No class argument in the VMM service. */
    return openKey(result, access, attributes, TRUE,
        (BOOLEAN)(WkPlatKind() == WK_PLATFORM_95 && (options & REG_OPTION_VOLATILE) != 0), disposition);
}

/* Fills an information structure: its fixed part first, then as much of
 * the variable part as fits, with NT's two answers for a short buffer. */
static NTSTATUS deliver(PVOID buffer, ULONG length, PULONG resultLength,
    const VOID *fixed, ULONG fixedBytes, ULONG nameOffset, PCWSTR name, ULONG nameChars,
    ULONG dataOffset, const VOID *data, ULONG dataBytes)
{
    ULONG required, i;
    required = name ? nameOffset + nameChars * sizeof(WCHAR) : 0;
    if (data) required = dataOffset + dataBytes;
    if (required < fixedBytes) required = fixedBytes;
    if (resultLength) *resultLength = required;
    if (length < fixedBytes) return STATUS_BUFFER_TOO_SMALL;
    copy(buffer, fixed, fixedBytes);
    for (i = 0; name && i < nameChars && nameOffset + (i + 1) * sizeof(WCHAR) <= length; ++i)
        ((PWCHAR)((PUCHAR)buffer + nameOffset))[i] = name[i];
    if (data) {
        ULONG fit = length > dataOffset ? length - dataOffset : 0;
        copy((PUCHAR)buffer + dataOffset, data, fit < dataBytes ? fit : dataBytes);
    }
    return length < required ? STATUS_BUFFER_OVERFLOW : STATUS_SUCCESS;
}

static NTSTATUS describeValue(PCSTR name, ULONG type, const UCHAR *data, ULONG bytes,
    KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG resultLength)
{
    WCHAR wide[WK_NAME_CHARS];
    ULONG nameChars = 0;
    if (kind == KeyValueBasicInformation || kind == KeyValueFullInformation) {
        NTSTATUS status = widenRegistryName(name, wide, &nameChars);
        if (!NT_SUCCESS(status)) return status;
    }
    switch (kind) {
    case KeyValueBasicInformation: {
        KEY_VALUE_BASIC_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name);
        zero(&fixed, sizeof(fixed));
        fixed.Type = type;
        fixed.NameLength = nameChars * sizeof(WCHAR);
        return deliver(buffer, length, resultLength, &fixed, at, at, wide, nameChars, 0, NULL, 0);
    }
    case KeyValueFullInformation: {
        KEY_VALUE_FULL_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_VALUE_FULL_INFORMATION, Name);
        zero(&fixed, sizeof(fixed));
        fixed.Type = type;
        fixed.NameLength = nameChars * sizeof(WCHAR);
        fixed.DataOffset = (at + fixed.NameLength + 3) & ~3UL;
        fixed.DataLength = bytes;
        return deliver(buffer, length, resultLength, &fixed, at, at, wide, nameChars, fixed.DataOffset, data, bytes);
    }
    case KeyValuePartialInformation: {
        KEY_VALUE_PARTIAL_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
        zero(&fixed, sizeof(fixed));
        fixed.Type = type;
        fixed.DataLength = bytes;
        return deliver(buffer, length, resultLength, &fixed, at, 0, NULL, 0, at, data, bytes);
    }
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

/* The value of an overlay key by canonical name; form receives the name's
 * canonical form (WK_NAME_CHARS characters at most). */
static NTSTATUS overlayValue(WK_VOLATILE_KEY *key, PCSTR name, PWSTR form, PULONG chars,
    WK_VOLATILE_VALUE ***found)
{
    WK_VOLATILE_VALUE **link;
    ULONG bytes = 0;
    NTSTATUS status;
    while (bytes < WK_NAME_CHARS && name[bytes]) ++bytes;
    if (bytes >= WK_NAME_CHARS) return STATUS_NAME_TOO_LONG;
    status = foldComponent(name, bytes, form, chars);
    if (!NT_SUCCESS(status)) return status;
    for (link = &key->Values; *link; link = &(*link)->Next) {
        ULONG i;
        if ((*link)->IdentityChars != *chars) continue;
        for (i = 0; i < *chars && (*link)->Identity[i] == form[i]; ++i) ;
        if (i == *chars) break;
    }
    *found = link;
    return STATUS_SUCCESS;
}

static NTSTATUS readKeyValue(const WK_KEY *key, PCSTR name, PULONG type, PUCHAR *data, PULONG bytes)
{
    WK_VOLATILE_VALUE *value, **link;
    WCHAR form[WK_NAME_CHARS];
    ULONG chars;
    NTSTATUS status;
    if (!key->Overlay) return readValue(key->Key, name, type, data, bytes, FALSE);
    status = overlayValue(key->Overlay, name, form, &chars, &link);
    if (!NT_SUCCESS(status)) return status;
    value = *link;
    if (!value) return STATUS_OBJECT_NAME_NOT_FOUND;
    *type = value->Type;
    *data = value->Data;
    *bytes = value->Bytes;
    return STATUS_SUCCESS;
}

static NTSTATUS describeKeyValue(const WK_KEY *key, PCSTR name, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    ULONG type, bytes;
    PUCHAR data;
    NTSTATUS status = readKeyValue(key, name, &type, &data, &bytes);
    if (!NT_SUCCESS(status)) return status;
    status = describeValue(name, type, data, bytes, kind, buffer, length, resultLength);
    if (!key->Overlay) regFree(data);
    return status;
}

static NTSTATUS NTAPI rawZwQueryValueKey(HANDLE handle, PUNICODE_STRING valueName,
    KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG resultLength)
{
    char name[WK_NAME_CHARS];
    WK_KEY *record;
    NTSTATUS status;
    enterRegistry();
    status = recordOfHandle(handle, &record);
    if (record) {
        status = nameOf(valueName, name);
        if (NT_SUCCESS(status))
            status = describeKeyValue(record, name, kind, buffer, length, resultLength);
        WkObjectDereference(record);
    }
    leaveRegistry();
    return status;
}

static NTSTATUS writeOverlay(WK_VOLATILE_KEY *key, PCSTR name, BOOLEAN deleting,
    ULONG type, const VOID *data, ULONG bytes)
{
    WK_VOLATILE_VALUE **link, *old, *value;
    WCHAR form[WK_NAME_CHARS];
    ULONG chars = 0, formChars, at;
    NTSTATUS status = overlayValue(key, name, form, &formChars, &link);
    if (!NT_SUCCESS(status)) return status;
    old = *link;
    if (deleting) {
        if (!old) return STATUS_OBJECT_NAME_NOT_FOUND;
        *link = old->Next;
    } else {
        while (name[chars]) ++chars;
        if (chars >= 0x7fffffffUL - sizeof(*value) ||
            bytes > 0x7fffffffUL - sizeof(*value) - chars - 1)
            return STATUS_INSUFFICIENT_RESOURCES;
        /* The canonical name follows the name, on a character boundary. */
        at = ((ULONG)FIELD_OFFSET(WK_VOLATILE_VALUE, Data) + bytes + chars + 2) & ~1UL;
        if (at > 0x7fffffffUL - formChars * sizeof(WCHAR)) return STATUS_INSUFFICIENT_RESOURCES;
        value = regAlloc(at + formChars * sizeof(WCHAR));
        if (!value) return STATUS_INSUFFICIENT_RESOURCES;
        value->Next = old ? old->Next : NULL;
        value->Type = type;
        value->Bytes = bytes;
        value->Name = (PSTR)value->Data + bytes;
        value->Identity = (PCWSTR)((PUCHAR)value + at);
        value->IdentityChars = formChars;
        copy(value->Data, data, bytes);
        copy(value->Name, name, chars + 1);
        copy((PWSTR)value->Identity, form, formChars * sizeof(WCHAR));
        *link = value;
    }
    regFree(old);
    return STATUS_SUCCESS;
}

static NTSTATUS changeValue(HANDLE handle, PUNICODE_STRING valueName,
    BOOLEAN deleting, ULONG type, PVOID data, ULONG bytes)
{
    char name[WK_NAME_CHARS];
    WK_KEY *record;
    NTSTATUS status;
    enterRegistry();
    status = recordOfHandle(handle, &record);
    if (record) {
        /* nameOf holds the encoded name to 255 bytes and its terminator, what
         * enumeration returns; an overlay value name past that is refused as
         * the overlay always refused one. */
        status = nameOf(valueName, name);
        if (record->Overlay && !deleting && status == STATUS_NAME_TOO_LONG) status = STATUS_INVALID_PARAMETER;
        if (NT_SUCCESS(status)) {
            if (record->Overlay)
                status = writeOverlay(record->Overlay, name, deleting, type, data, bytes);
            else if (deleting) status = fromWin32(WkPlatRegDeleteValue(record->Key, name));
            else status = writeValue(record->Key, name, type, data, bytes);
        }
        WkObjectDereference(record);
    }
    leaveRegistry();
    return status;
}

static NTSTATUS NTAPI rawZwSetValueKey(HANDLE handle, PUNICODE_STRING valueName, ULONG titleIndex,
    ULONG type, PVOID data, ULONG bytes)
{
    (void)titleIndex;
    return changeValue(handle, valueName, FALSE, type, data, bytes);
}

static NTSTATUS NTAPI rawZwDeleteValueKey(HANDLE handle, PUNICODE_STRING valueName)
{
    return changeValue(handle, valueName, TRUE, 0, NULL, 0);
}

static NTSTATUS valueNameAt(const WK_KEY *key, ULONG index, PSTR name)
{
    ULONG chars = WK_NAME_CHARS, type = 0, bytes = 0;
    if (key->Overlay) {
        WK_VOLATILE_VALUE *value = key->Overlay->Values;
        while (value && index) value = value->Next, --index;
        if (!value) return STATUS_NO_MORE_ENTRIES;
        for (chars = 0; chars < WK_NAME_CHARS && value->Name[chars]; ++chars)
            name[chars] = value->Name[chars];
        if (chars == WK_NAME_CHARS) return STATUS_BUFFER_OVERFLOW;
        name[chars] = 0;
        return STATUS_SUCCESS;
    }
    return fromWin32(WkPlatRegEnumValue(key->Key, index, name, &chars, &type, NULL, &bytes));
}

/* By canonical identity: the same root, key's identity beginning child's,
 * and exactly one component more in child's. The root key ("") has no
 * component of its own. */
static BOOLEAN isOverlayChild(const WK_KEY *key, const WK_VOLATILE_KEY *child)
{
    ULONG prefix = 0, i, ends = 0;
    if (!key->Path || !key->Identity) return FALSE;
    if (key->Overlay) return child->Parent == key->Overlay;
    if (key->Root != child->Root) return FALSE;
    if (key->Path[0]) {
        prefix = key->IdentityChars;
        if (child->IdentityChars <= prefix) return FALSE;
        for (i = 0; i < prefix; ++i) if (child->Identity[i] != key->Identity[i]) return FALSE;
    }
    for (i = prefix; i < child->IdentityChars; ++i) if (!child->Identity[i]) ++ends;
    return ends == 1;
}

/* The canonical form of child's last component. */
static PCWSTR overlayLeaf(const WK_VOLATILE_KEY *child, PULONG chars)
{
    ULONG start = child->IdentityChars - 1;
    while (start && child->Identity[start - 1]) --start;
    *chars = child->IdentityChars - 1 - start;
    return child->Identity + start;
}

/* Whether an overlay child of key hides the native subkey name, by
 * canonical identity. On 98 and Me an extended native name has no
 * canonical form, and every overlay name there is ASCII, which an extended
 * name never equals. A name that cannot be decoded on 95 fails. */
static NTSTATUS overlayShadowsChild(const WK_KEY *key, PCSTR name, PBOOLEAN shadowed)
{
    const WK_VOLATILE_KEY *child;
    WCHAR form[WK_NAME_CHARS];
    ULONG chars = 0, leafChars, i, bytes = nameBytes(name);
    BOOLEAN folded = FALSE;
    *shadowed = FALSE;
    for (child = overlayRoots; child; child = child->Next) {
        PCWSTR leaf;
        if (!isOverlayChild(key, child)) continue;
        if (!folded) {
            NTSTATUS status;
            if (!WkPlat31IsWindows95() && isExtended(name, bytes)) return STATUS_SUCCESS;
            status = foldComponent(name, bytes, form, &chars);
            if (!NT_SUCCESS(status)) return status;
            folded = TRUE;
        }
        leaf = overlayLeaf(child, &leafChars);
        if (leafChars != chars) continue;
        for (i = 0; i < chars && leaf[i] == form[i]; ++i) ;
        if (i == chars) {
            *shadowed = TRUE;
            break;
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS subkeyNameAt(const WK_KEY *key, ULONG index, PSTR name, WK_VOLATILE_KEY **overlay)
{
    WK_VOLATILE_KEY *child;
    ULONG nativeIndex, chars;
    LONG error;
    *overlay = NULL;
    if (!key->Overlay) {
        if (!overlayRoots || !key->Path) return fromWin32(WkPlatRegEnumKey(key->Key, index, name, WK_NAME_CHARS));
        for (nativeIndex = 0; ; ++nativeIndex) {
            error = WkPlatRegEnumKey(key->Key, nativeIndex, name, WK_NAME_CHARS);
            if (error == WK_ERROR_NO_MORE_ITEMS) break;
            if (error != WK_ERROR_SUCCESS) return fromWin32(error);
            {
                BOOLEAN shadowed;
                NTSTATUS status = overlayShadowsChild(key, name, &shadowed);
                if (!NT_SUCCESS(status)) return status;
                if (shadowed) continue;
            }
            if (!index) return STATUS_SUCCESS;
            --index;
        }
    }
    for (child = key->Overlay ? key->Overlay->Children : overlayRoots; child; child = child->Next) {
        if (!isOverlayChild(key, child)) continue;
        if (!index) {
            PCSTR leaf = leafName(child->Path);
            for (chars = 0; leaf[chars]; ++chars) {
                if (chars == WK_NAME_CHARS - 1) return STATUS_BUFFER_OVERFLOW;
                name[chars] = leaf[chars];
            }
            name[chars] = 0;
            *overlay = child;
            return STATUS_SUCCESS;
        }
        --index;
    }
    return STATUS_NO_MORE_ENTRIES;
}

/* The counts and the longest of key's subkeys and values, in NT's lengths;
 * an undecodable native name fails the measurement. */
/* A native name's length in decoded characters, for measurement. ASCII is
 * one character a byte. An extended name is decoded on Windows 95, one
 * retry covering a transient failure; on 98 and Me there is no decoder,
 * so its byte count is not its character count and it has no length.
 * Either way a name without one fails the measurement. */
static NTSTATUS decodedChars(PCSTR name, PWSTR wide, PULONG chars)
{
    if (isExtended(name, nameBytes(name)) && !WkPlat31IsWindows95()) return STATUS_UNMAPPABLE_CHARACTER;
    if (NT_SUCCESS(widenRegistryName(name, wide, chars)) || NT_SUCCESS(widenRegistryName(name, wide, chars)))
        return STATUS_SUCCESS;
    return STATUS_UNMAPPABLE_CHARACTER;
}

static NTSTATUS measureKey(const WK_KEY *key, KEY_FULL_INFORMATION *fixed)
{
    char name[WK_NAME_CHARS];
    WCHAR wide[WK_NAME_CHARS];
    ULONG i, chars, type, bytes;
    PUCHAR data;
    WK_VOLATILE_KEY *overlay;
    NTSTATUS status;
    /* NT's lengths are those of the decoded names. */
    for (i = 0; NT_SUCCESS(status = subkeyNameAt(key, i, name, &overlay)); ++i) {
        if (overlay) overlayLeaf(overlay, &chars);
        else if (!NT_SUCCESS(status = decodedChars(name, wide, &chars))) return status;
        if (chars * sizeof(WCHAR) > fixed->MaxNameLen) fixed->MaxNameLen = chars * sizeof(WCHAR);
    }
    if (status == STATUS_UNMAPPABLE_CHARACTER) return status;
    fixed->SubKeys = i;
    if (key->Overlay) {
        /* Each overlay value's canonical form has its decoded length. */
        const WK_VOLATILE_VALUE *value;
        for (i = 0, value = key->Overlay->Values; value; value = value->Next, ++i) {
            if (value->IdentityChars * sizeof(WCHAR) > fixed->MaxValueNameLen)
                fixed->MaxValueNameLen = value->IdentityChars * sizeof(WCHAR);
            if (value->Bytes > fixed->MaxValueDataLen) fixed->MaxValueDataLen = value->Bytes;
        }
        fixed->Values = i;
        return STATUS_SUCCESS;
    }
    for (i = 0; NT_SUCCESS(valueNameAt(key, i, name)); ++i) {
        status = decodedChars(name, wide, &chars);
        if (!NT_SUCCESS(status)) return status;
        if (chars * sizeof(WCHAR) > fixed->MaxValueNameLen) fixed->MaxValueNameLen = chars * sizeof(WCHAR);
        if (!NT_SUCCESS(readKeyValue(key, name, &type, &data, &bytes))) continue;
        regFree(data);
        if (bytes > fixed->MaxValueDataLen) fixed->MaxValueDataLen = bytes;
    }
    fixed->Values = i;
    return STATUS_SUCCESS;
}

/* A key's information for ZwQueryKey and ZwEnumerateKey; key is asked for
 * the full form only. Windows 95 keeps no class, title or write time. */
static NTSTATUS describeKey(const WK_KEY *key, PCSTR name, KEY_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    WCHAR wide[WK_PATH_BYTES];
    ULONG chars = 0;
    if (kind == KeyBasicInformation || kind == KeyNodeInformation) {
        NTSTATUS status = widenRegistryName(name, wide, &chars);
        if (!NT_SUCCESS(status)) return status;
    }
    switch (kind) {
    case KeyBasicInformation: {
        KEY_BASIC_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_BASIC_INFORMATION, Name);
        zero(&fixed, sizeof(fixed));
        fixed.NameLength = chars * sizeof(WCHAR);
        return deliver(buffer, length, resultLength, &fixed, at, at, wide, chars, 0, NULL, 0);
    }
    case KeyNodeInformation: {
        KEY_NODE_INFORMATION fixed;
        ULONG at = (ULONG)FIELD_OFFSET(KEY_NODE_INFORMATION, Name);
        zero(&fixed, sizeof(fixed));
        fixed.ClassOffset = 0xffffffffUL;
        fixed.NameLength = chars * sizeof(WCHAR);
        return deliver(buffer, length, resultLength, &fixed, at, at, wide, chars, 0, NULL, 0);
    }
    case KeyFullInformation: {
        KEY_FULL_INFORMATION fixed;
        zero(&fixed, sizeof(fixed));
        fixed.ClassOffset = 0xffffffffUL;
        {
            NTSTATUS status = measureKey(key, &fixed);
            if (!NT_SUCCESS(status)) return status;
        }
        return deliver(buffer, length, resultLength, &fixed, (ULONG)FIELD_OFFSET(KEY_FULL_INFORMATION, Class),
            0, NULL, 0, 0, NULL, 0);
    }
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

static NTSTATUS describeSubkey(const WK_KEY *key, PCSTR name, WK_VOLATILE_KEY *overlay,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    WK_KEY child;
    char path[WK_PATH_BYTES];
    ULONG i = 0, j;
    NTSTATUS status;
    PWSTR identity = NULL;
    child.Overlay = overlay;
    child.Root = key->Root;
    child.Identity = NULL;
    child.IdentityChars = 0;
    if (overlay) {
        child.Key = 0;
        child.Path = overlay->Path;
        child.Identity = overlay->Identity;
        child.IdentityChars = overlay->IdentityChars;
    } else {
        /* The subkey's identity is its parent's, the root's empty
         * component left out, and the whole leaf's canonical form: a
         * native leaf can hold a 0x5C trail byte, so it is not split. A
         * subkey whose path does not fit is refused, not opened. */
        ULONG parentBytes = nameBytes(key->Path), leafBytes = nameBytes(name);
        ULONG parentChars = key->Path[0] ? key->IdentityChars : 0, leafChars;
        /* The identity's components are zero-terminated: the parent's ends
         * its last one, so no separator is stored between them. */
        if (!key->Identity || parentBytes + (parentBytes ? 1 : 0) + leafBytes >= sizeof(path))
            return STATUS_NAME_TOO_LONG;
        for (; key->Path[i]; ++i) path[i] = key->Path[i];
        if (i) path[i++] = '\\';
        for (j = 0; name[j]; ++j) path[i++] = name[j];
        path[i] = 0;
        child.Path = path;
        identity = regAlloc((parentChars + leafBytes + 1) * sizeof(WCHAR));
        if (!identity) return STATUS_INSUFFICIENT_RESOURCES;
        copy(identity, key->Identity, parentChars * sizeof(WCHAR));
        status = foldComponent(name, leafBytes, identity + parentChars, &leafChars);
        if (!NT_SUCCESS(status)) {
            regFree(identity);
            return status;
        }
        identity[parentChars + leafChars] = 0;
        child.Identity = identity;
        child.IdentityChars = parentChars + leafChars + 1;
        status = fromWin32(WkPlatRegOpenKey(key->Key, name, &child.Key));
        if (!NT_SUCCESS(status)) {
            regFree(identity);
            return status;
        }
    }
    status = describeKey(&child, name, KeyFullInformation, buffer, length, resultLength);
    if (child.Key) WkPlatRegCloseKey(child.Key);
    if (identity) regFree(identity);
    return status;
}

static NTSTATUS NTAPI rawZwEnumerateKey(HANDLE handle, ULONG index, KEY_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    char name[WK_NAME_CHARS];
    WK_KEY *record;
    WK_VOLATILE_KEY *overlay;
    NTSTATUS status;
    enterRegistry();
    status = recordOfHandle(handle, &record);
    if (record) {
        status = subkeyNameAt(record, index, name, &overlay);
        if (NT_SUCCESS(status)) {
            if (kind == KeyFullInformation)
                status = describeSubkey(record, name, overlay, buffer, length, resultLength);
            else status = describeKey(record, name, kind, buffer, length, resultLength);
        }
        WkObjectDereference(record);
    }
    leaveRegistry();
    return status;
}

static NTSTATUS NTAPI rawZwQueryKey(HANDLE handle, KEY_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    WK_KEY *record;
    PCSTR name;
    NTSTATUS status;
    enterRegistry();
    status = recordOfHandle(handle, &record);
    if (record) {
        if (record->Path[0]) name = leafName(record->Path);
        else name = record->Root == WK_HKEY_LOCAL_MACHINE ? "MACHINE" : record->Root == WK_HKEY_USERS ? "USER" : "";
        status = describeKey(record, name, kind, buffer, length, resultLength);
        WkObjectDereference(record);
    }
    leaveRegistry();
    return status;
}

/* Called with the namespace serialized, while the open list is protected
 * against close. Native handles stay owned by their records until release. */
static BOOLEAN sameIdentity(const WK_KEY *a, const WK_KEY *b)
{
    ULONG i;
    if (a->IdentityChars != b->IdentityChars) return FALSE;
    for (i = 0; i < a->IdentityChars; ++i) if (a->Identity[i] != b->Identity[i]) return FALSE;
    return TRUE;
}

static VOID invalidateKeyHandles(const WK_KEY *key)
{
    WK_KEY *record;
    ULONG token = regLock();
    for (record = openKeys; record; record = record->Next) {
        if (record->Deleted || record->Root != key->Root || record->Overlay != key->Overlay) continue;
        /* No decoding here: interrupts are disabled. */
        if (key->Overlay || sameIdentity(record, key)) {
            record->Deleted = TRUE;
            if (record != key) record->Overlay = NULL;
        }
    }
    regUnlock(token);
}

static NTSTATUS NTAPI rawZwDeleteKey(HANDLE handle)
{
    WK_KEY *record;
    char name[WK_NAME_CHARS];
    WK_VOLATILE_KEY *child;
    NTSTATUS status;
    enterRegistry();
    status = recordOfHandle(handle, &record);
    if (record) {
        NTSTATUS children = record->Path[0] ? subkeyNameAt(record, 0, name, &child) : STATUS_SUCCESS;
        if (children == STATUS_UNMAPPABLE_CHARACTER) status = children;
        else if (children != STATUS_NO_MORE_ENTRIES) status = STATUS_CANNOT_DELETE;
        else {
            if (!record->Overlay) status = fromWin32(WkPlatRegDeleteKey(record->Root, record->Path));
            if (NT_SUCCESS(status)) {
                invalidateKeyHandles(record);
                /* The handle can be closed while this operation holds its
                 * reference, in which case it is already off the list. */
                record->Deleted = TRUE;
                if (record->Overlay) {
                    removeOverlay(record->Overlay);
                    record->Overlay = NULL;
                }
            }
        }
        WkObjectDereference(record);
    }
    leaveRegistry();
    return status;
}

static NTSTATUS NTAPI rawZwEnumerateValueKey(HANDLE handle, ULONG index, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG resultLength)
{
    char name[WK_NAME_CHARS];
    WK_KEY *record;
    NTSTATUS status;
    enterRegistry();
    status = recordOfHandle(handle, &record);
    if (record) {
        status = valueNameAt(record, index, name);
        if (NT_SUCCESS(status)) status = describeKeyValue(record, name, kind, buffer, length, resultLength);
        WkObjectDereference(record);
    }
    leaveRegistry();
    return status;
}

NTSTATUS WkRegOpenAnsi(WK_HKEY root, PCSTR subkey, BOOLEAN create, ACCESS_MASK access, PHANDLE handle)
{
    NTSTATUS status;
    ULONG length = 0;
    PSTR path;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    if (!subkey) subkey = "";
    while (subkey[length]) ++length;
    path = regAlloc(length + 1);
    if (!path) return STATUS_INSUFFICIENT_RESOURCES;
    copy(path, subkey, length + 1);
    status = checkAnsiSeparators(path, length);
    if (!NT_SUCCESS(status)) {
        regFree(path);
        return status;
    }
    normalizePath(path);
    enterRegistry();
    /* Io's internal paths can require creation of their private parents. */
    status = openPath(handle, access, root, path, create, FALSE, FALSE, NULL);
    leaveRegistry();
    regFree(path);
    return status;
}

BOOLEAN WkRegReadString(HANDLE handle, PCSTR name, PCHAR out, ULONG bytes)
{
    WK_KEY *key;
    ULONG type, size, i;
    PUCHAR data;
    BOOLEAN copied = FALSE;
    if (!bytes) return FALSE;
    enterRegistry();
    if (NT_SUCCESS(recordOfHandle(handle, &key))) {
        if (NT_SUCCESS(readKeyValue(key, name, &type, &data, &size))) {
            if (type == REG_SZ && size >= sizeof(WCHAR)) {
                const WCHAR *text = (const WCHAR *)data;
                for (i = 0; i < size / sizeof(WCHAR) && i + 1 < bytes && text[i]; ++i) {
                    if (text[i] > 0x7f) break;
                    out[i] = (CHAR)text[i];
                }
                out[i] = 0;
                copied = text[0] && (i == size / sizeof(WCHAR) || i + 1 == bytes || !text[i]);
            }
            if (!key->Overlay) regFree(data);
        }
        WkObjectDereference(key);
    }
    leaveRegistry();
    return copied;
}

static PVOID regObject(HANDLE handle)
{
    PVOID object;
    if (!NT_SUCCESS(WkHandleReferenceObject(handle, WK_HANDLE_KEY, 0, &object, NULL))) return NULL;
    return object;
}

static VOID regRelease(PVOID object) { WkObjectDereference(object); }

static NTSTATUS regName(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING name)
{
    PSTR path = pathBuffer();
    WK_HKEY root;
    WK_KEY *parent;
    const char *prefix;
    ULONG n = 0, i;
    NTSTATUS status;
    if (!path) return STATUS_INSUFFICIENT_RESOURCES;
    enterRegistry();
    status = locateAttributes(attributes, path, &root, &parent);
    leaveRegistry();
    if (!NT_SUCCESS(status)) { WkPoolFree(path); return status; }
    prefix = (parent ? parent->Root : root) == WK_HKEY_USERS ? "\\Registry\\User" : "\\Registry\\Machine";
    /* The prefix, the parent's path (a chain of relative opens has no
     * bound but the counted name's) and the name below WK_PATH_BYTES. */
    if (parent) while (parent->Path[n]) ++n;
    if (n + WK_PATH_BYTES + 32 > 0x7fff) {
        if (parent) WkObjectDereference(parent);
        WkPoolFree(path);
        return STATUS_NAME_TOO_LONG;
    }
    name->Buffer = regAlloc((n + WK_PATH_BYTES + 32) * sizeof(WCHAR));
    n = 0;
    if (!name->Buffer) {
        if (parent) WkObjectDereference(parent);
        WkPoolFree(path);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (i = 0; prefix[i]; ++i) name->Buffer[n++] = (UCHAR)prefix[i];
    /* Decoded as the names were encoded: no more characters than bytes. */
    if (parent && parent->Path[0]) {
        name->Buffer[n++] = '\\';
        status = widenRegistryName(parent->Path, name->Buffer + n, &i);
        n += i;
    }
    if (NT_SUCCESS(status) && path[0]) {
        name->Buffer[n++] = '\\';
        status = widenRegistryName(path, name->Buffer + n, &i);
        n += i;
    }
    if (!NT_SUCCESS(status)) {
        regFree(name->Buffer);
        name->Buffer = NULL;
        if (parent) WkObjectDereference(parent);
        WkPoolFree(path);
        return status;
    }
    name->Buffer[n] = 0;
    name->Length = (USHORT)(n * sizeof(WCHAR));
    name->MaximumLength = name->Length + sizeof(WCHAR);
    if (parent) WkObjectDereference(parent);
    WkPoolFree(path);
    return STATUS_SUCCESS;
}
#include "wdmregwrap.h"

static NTSTATUS NTAPI regZwFlushKey(HANDLE handle)
{
    WK_KEY *key;
    NTSTATUS status;
    enterRegistry();
    status = recordOfHandle(handle, &key);
    if (key) {
        if (WkPlatKind() == WK_PLATFORM_3X) status = STATUS_NOT_IMPLEMENTED;
        else if (!key->Overlay) status = fromWin32(WkPlatRegFlushKey(key->Key));
        WkObjectDereference(key);
    }
    leaveRegistry();
    return status;
}

static VOID regClose(HANDLE handle)
{
    UCHAR kind; ULONG_PTR value;
    if (WkHandleRemove(handle, &kind, &value) && kind == WK_HANDLE_KEY) WkRegCloseKey(value);
}
#include "wdmregroot.h"
static NTSTATUS regUserRoot(PSTR buffer, ULONG chars)
{
    /* Older platform bindings use the default hive. */
    return regUserRootText(TRUE, NULL, buffer, chars);
}
static const WCHAR rootIdentity[1] = { 0 };    /* one empty component */

static NTSTATUS reg95UserHandle(ACCESS_MASK access, PHANDLE handle)
{
    WK_HKEY key;
    LONG error = WkPlatRegOpenKey(WK_HKEY_CURRENT_USER, "", &key);
    if (error != WK_ERROR_SUCCESS) return fromWin32(error);
    return handleOf(key, WK_HKEY_CURRENT_USER, "", NULL, access, rootIdentity, 1, handle);
}

static PCWSTR reg95EnvironmentValue(PCWSTR environment, PCWSTR name, ULONG length, PULONG valueChars)
{
    REG_UPCASE upcase = (REG_UPCASE)WkRtl95UnicodeLookup("RtlUpcaseUnicodeChar", FALSE);
    ULONG left = 0x8000;
    while (left && *environment) {
        ULONG size = 0, i;
        while (size < left && environment[size]) ++size;
        if (size == left) break;
        if (length < size && environment[length] == '=') {
            for (i = 0; i < length; ++i)
                if (upcase(environment[i]) != upcase(name[i])) break;
            if (i == length) {
                *valueChars = size - length - 1;
                return environment + length + 1;
            }
        }
        environment += size + 1;
        left -= size + 1;
    }
    return NULL;
}

static NTSTATUS reg95Expand(PCWSTR source, ULONG bytes, PCWSTR environment, PWSTR *buffer, PULONG resultBytes)
{
    const ULONG maxChars = 0x7fff;
    ULONG limit = bytes / sizeof(WCHAR), from, written, pass;
    PWSTR output = NULL;
    for (pass = 0; pass < 2; ++pass) {
        written = 0;
        for (from = 0; from < limit && source[from]; ) {
            ULONG count = 1, consumed = 1;
            PCWSTR part = source + from;
            if (*part == '%') {
                ULONG end = from + 1;
                while (end < limit && source[end] && source[end] != '%') ++end;
                if (end < limit && source[end] == '%' && end > from + 1) {
                    PCWSTR value = reg95EnvironmentValue(environment, part + 1, end - from - 1, &count);
                    consumed = end - from + 1;
                    if (value) part = value;
                    else count = consumed;
                }
            }
            if (count >= maxChars - written || (output && count >= *resultBytes / sizeof(WCHAR) - written)) {
                if (output) regFree(output);
                return STATUS_BUFFER_TOO_SMALL;
            }
            if (output && count) copy(output + written, part, count * sizeof(WCHAR));
            written += count;
            from += consumed;
        }
        if (!output) {
            *resultBytes = (written + 1) * sizeof(WCHAR);
            output = regAlloc(*resultBytes);
            if (!output) return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    output[written] = 0;
    *buffer = output;
    *resultBytes = (written + 1) * sizeof(WCHAR);
    return STATUS_SUCCESS;
}

#define WK_REG_VMM95 1
#include "wdmregrtl.h"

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
    if (!source) { target->Length = 0; return; }
    n = source->Length < target->MaximumLength ? source->Length : target->MaximumLength;
    if (n) copy(target->Buffer, source->Buffer, n);
    target->Length = n;
    terminateIfRoom(target);
}

/* vxd_mem.c supplies memmove in the freestanding VMM build. */
void *WK_CDECL memmove(void *destination, const void *source, size_t count);

static NTSTATUS appendWide(PUNICODE_STRING target, PCWSTR text, ULONG bytes)
{
    if (target->Length + bytes > target->MaximumLength) return STATUS_BUFFER_TOO_SMALL;
    memmove((PUCHAR)target->Buffer + target->Length, text, bytes);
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
    /* An empty counted source does not terminate the destination. */
    if (!source || !source->Buffer || !source->Length) return STATUS_SUCCESS;
    return appendWide(target, source->Buffer, source->Length);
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
    { "ZwFlushKey", (PVOID)regZwFlushKey },
    { "CmRegisterCallback", (PVOID)regRegister },
    { "CmUnRegisterCallback", (PVOID)regUnregister },
    { "RtlQueryRegistryValues", (PVOID)wvRtlQueryRegistryValues },
    { "RtlWriteRegistryValue", (PVOID)wvRtlWriteRegistryValue },
    { "RtlDeleteRegistryValue", (PVOID)wvRtlDeleteRegistryValue },
    { "RtlCheckRegistryKey", (PVOID)wvRtlCheckRegistryKey },
    { "RtlCreateRegistryKey", (PVOID)wvRtlCreateRegistryKey },
    { "ZwOpenKey", (PVOID)regZwOpenKey },
    { "ZwCreateKey", (PVOID)regZwCreateKey },
    { "ZwQueryValueKey", (PVOID)regZwQueryValueKey },
    { "ZwSetValueKey", (PVOID)regZwSetValueKey },
    { "ZwDeleteValueKey", (PVOID)regZwDeleteValueKey },
    { "ZwQueryKey", (PVOID)regZwQueryKey },
    { "ZwDeleteKey", (PVOID)regZwDeleteKey },
    { "ZwEnumerateKey", (PVOID)regZwEnumerateKey },
    { "ZwEnumerateValueKey", (PVOID)regZwEnumerateValueKey },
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
