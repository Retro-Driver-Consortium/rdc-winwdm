/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* The bound Rtl registry names use the same notified Zw path on both
 * backends. The table walk and data delivery retain the VMM rules. */
#include "wdmregroot.h"

/* WDK 8.1 wdm.h encodes the expected type in the high byte. */
#define REG_TYPECHECK 0x00000100UL
#define REG_TYPE_MISMATCH ((NTSTATUS)0xc0000024L)
#ifdef WK_REG_VMM95
#define reg95Behavior() WkPlat31IsWindows95()
#else
#define reg95Behavior() FALSE
#endif
static VOID regCopy(PVOID target, const VOID *source, ULONG bytes)
{
    PUCHAR d = target; const UCHAR *s = source;
    while (bytes--) *d++ = *s++;
}
/* Bounded, and narrowed only after the bound: a name too long for a
 * UNICODE_STRING is refused, not wrapped to a short length that would name
 * the default value. */
static ULONG regLength(PCWSTR text) { ULONG n = 0; if (text) while (n < 0x8000 && text[n]) ++n; return n; }
static NTSTATUS regString(PCWSTR text, PUNICODE_STRING out)
{
    ULONG n = regLength(text);
    if (n > 0x7fff) return STATUS_NAME_TOO_LONG;
    out->Buffer = (PWSTR)text;
    out->Length = (USHORT)(n * sizeof(WCHAR));
    out->MaximumLength = out->Length;
    return STATUS_SUCCESS;
}
#ifdef WK_REG_VMM95
static NTSTATUS reg95OpenPath(HANDLE root, WCHAR *path, BOOLEAN create, ACCESS_MASK access,
    PHANDLE result)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING name;
    HANDLE parent = NULL;
    NTSTATUS status;
    ULONG leaf = regLength(path);
    if (create) {
        while (leaf && path[leaf - 1] == '\\') path[--leaf] = 0;
        while (leaf && path[leaf - 1] != '\\') --leaf;
        if (leaf > 1 && path[leaf]) {
            path[leaf - 1] = 0;
            status = regString(path, &name);
            if (!NT_SUCCESS(status)) return status;
            InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, root, NULL);
            status = regZwOpenKey(&parent, KEY_READ, &attributes);
            path[leaf - 1] = '\\';
            if (!NT_SUCCESS(status)) {
                /* \\Registry has no VMM key. Its mapped root can still
                 * be opened directly. Preserve all other open failures. */
                if (root || leaf != 10 || status != STATUS_OBJECT_PATH_SYNTAX_BAD) return status;
                status = regString(path, &name);
                if (!NT_SUCCESS(status)) return status;
                InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, root, NULL);
                return regZwOpenKey(result, access, &attributes);
            }
            root = parent;
            path += leaf;
        }
    }
    status = regString(path, &name);
    if (NT_SUCCESS(status)) {
        InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, root, NULL);
        if (create) status = regZwCreateKey(result, access, &attributes, 0, NULL, 0, NULL);
        else status = regZwOpenKey(result, access, &attributes);
    }
    if (parent) regClose(parent);
    return status;
}
#endif

static NTSTATUS regOpenRelativeAccess(ULONG relative, PCWSTR path, BOOLEAN create, ACCESS_MASK access, PHANDLE result)
{
    static const char *const roots[] = {
        "", "\\Registry\\Machine\\System\\CurrentControlSet\\Services",
        "\\Registry\\Machine\\System\\CurrentControlSet\\Control",
        "\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion",
        "\\Registry\\Machine\\Hardware\\DeviceMap"
    };
    char userRoot[128];
    ULONG base = relative & ~(RTL_REGISTRY_OPTIONAL | RTL_REGISTRY_HANDLE), n = 0, i;
    const char *prefix;
    WCHAR *buffer;
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    NTSTATUS status;
    if (relative & RTL_REGISTRY_HANDLE) {
        PVOID object = regObject((HANDLE)path);
        if (!object) return STATUS_INVALID_HANDLE;
        regRelease(object);
        *result = (HANDLE)path;
        return STATUS_SUCCESS;
    }
#ifdef WK_REG_VMM95
    if (base == RTL_REGISTRY_USER && reg95Behavior()) {
        HANDLE root;
        ULONG chars = regLength(path);
        if (chars >= 0x8000) return STATUS_NAME_TOO_LONG;
        buffer = regAlloc((chars + 1) * sizeof(WCHAR));
        if (!buffer) return STATUS_INSUFFICIENT_RESOURCES;
        while (chars && *path == '\\') { ++path; --chars; }
        if (chars) regCopy(buffer, path, chars * sizeof(WCHAR));
        buffer[chars] = 0;
        status = reg95UserHandle(chars ? KEY_READ : access, &root);
        if (NT_SUCCESS(status)) {
            if (!chars) *result = root;
            else {
                status = reg95OpenPath(root, buffer, create, access, result);
                regClose(root);
            }
        }
        regFree(buffer);
        return status;
    }
#endif
    if (base == RTL_REGISTRY_USER) {
        status = regUserRoot(userRoot, sizeof(userRoot));
        if (!NT_SUCCESS(status)) return status;
        prefix = userRoot;
    } else if (base < sizeof(roots) / sizeof(roots[0])) {
        prefix = roots[base];
    } else {
        return STATUS_INVALID_PARAMETER;
    }
    if (regLength(path) > 0x7f00) return STATUS_NAME_TOO_LONG;
    buffer = regAlloc((regLength(path) + 128) * sizeof(WCHAR));
    if (!buffer) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; prefix[i]; ++i) buffer[n++] = (UCHAR)prefix[i];
    if (base && path && *path && *path != '\\') buffer[n++] = '\\';
    if (path) for (i = 0; path[i]; ++i) buffer[n++] = path[i];
    buffer[n] = 0;
#ifdef WK_REG_VMM95
    if (reg95Behavior() && create) {
        status = reg95OpenPath(NULL, buffer, TRUE, access, result);
        regFree(buffer);
        return status;
    }
#endif
    status = regString(buffer, &name);
    if (!NT_SUCCESS(status)) { regFree(buffer); return status; }
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (create) status = regZwCreateKey(result, access, &attributes, 0, NULL, 0, NULL);
    else status = regZwOpenKey(result, access, &attributes);
    regFree(buffer);
    return status;
}
static NTSTATUS regOpenRelative(ULONG relative, PCWSTR path, BOOLEAN create, PHANDLE result)
{
    return regOpenRelativeAccess(relative, path, create, create ? KEY_ALL_ACCESS : KEY_READ, result);
}
static NTSTATUS NTAPI wvRtlWriteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value,
    ULONG type, PVOID data, ULONG bytes)
{
    HANDLE key;
    UNICODE_STRING name;
    NTSTATUS status = regString(value, &name);
    if (!NT_SUCCESS(status)) return status;
    status = regOpenRelative(relative, path, TRUE, &key);
    if (NT_SUCCESS(status)) {
        status = regZwSetValueKey(key, &name, 0, type, data, bytes);
        if (!(relative & RTL_REGISTRY_HANDLE)) regClose(key);
    }
    return status;
}
static NTSTATUS NTAPI wvRtlDeleteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value)
{
    HANDLE key;
    UNICODE_STRING name;
    NTSTATUS status = regString(value, &name);
    if (!NT_SUCCESS(status)) return status;
    status = regOpenRelativeAccess(relative, path, FALSE, KEY_SET_VALUE, &key);
    if (NT_SUCCESS(status)) {
        status = regZwDeleteValueKey(key, &name);
        if (!(relative & RTL_REGISTRY_HANDLE)) regClose(key);
    }
    return status;
}
static NTSTATUS regCheckOrCreate(ULONG relative, PWSTR path, BOOLEAN create)
{
    HANDLE key;
    NTSTATUS status = regOpenRelative(relative, path, create, &key);
    if (NT_SUCCESS(status) && (!(relative & RTL_REGISTRY_HANDLE) || (!create && reg95Behavior())))
        regClose(key);
    return status;
}
static NTSTATUS NTAPI wvRtlCheckRegistryKey(ULONG relative, PWSTR path) { return regCheckOrCreate(relative, path, FALSE); }
static NTSTATUS NTAPI wvRtlCreateRegistryKey(ULONG relative, PWSTR path) { return regCheckOrCreate(relative, path, TRUE); }
#include "wdmregstr.h"
/* One value handed to a table entry: its DIRECT target or its routine. */
static NTSTATUS handUnexpanded(PRTL_QUERY_REGISTRY_TABLE entry, PWSTR name, ULONG type,
    PVOID data, ULONG bytes, PVOID context)
{
    if (entry->Flags & RTL_QUERY_REGISTRY_DIRECT) {
        if (regIsString(type)) {
            PUNICODE_STRING target = entry->EntryContext;
            ULONG keep = bytes >= sizeof(WCHAR) ? bytes - sizeof(WCHAR) : 0;
            if (bytes > 0xfffe) return STATUS_BUFFER_TOO_SMALL;
            if (!target->Buffer) {
                target->Buffer = regAlloc(bytes ? bytes : sizeof(WCHAR));
                if (!target->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
                target->MaximumLength = (USHORT)(bytes ? bytes : sizeof(WCHAR));
            } else if (bytes > target->MaximumLength) {
                return STATUS_BUFFER_TOO_SMALL;
            }
            regCopy(target->Buffer, data, bytes);
            target->Length = (USHORT)keep;
        } else if (bytes <= sizeof(ULONG)) {
            regCopy(entry->EntryContext, data, bytes);
        } else {
            /* NT's form: a leading signed size; negative means data only,
             * positive means length, type, then data. */
            LONG size = *(PLONG)entry->EntryContext;
            if (size < 0) {
                if ((ULONG)-size < bytes) return STATUS_BUFFER_TOO_SMALL;
                regCopy(entry->EntryContext, data, bytes);
            } else {
                PULONG header = entry->EntryContext;
                if ((ULONG)size < bytes + 2 * sizeof(ULONG)) return STATUS_BUFFER_TOO_SMALL;
                header[0] = bytes;
                header[1] = type;
                regCopy(header + 2, data, bytes);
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
            if (!NT_SUCCESS(status) && !(reg95Behavior() && status == STATUS_BUFFER_TOO_SMALL))
                return status;
            item += chars + 1;
        }
        return STATUS_SUCCESS;
    }
    /* No environment to expand against: an expandable string is itself. */
    if (type == WK_REG_EXPAND_SZ && !(entry->Flags & RTL_QUERY_REGISTRY_NOEXPAND)) type = WK_REG_SZ;
    {
        NTSTATUS status = entry->QueryRoutine(name, type, data, bytes, context, entry->EntryContext);
        return reg95Behavior() && status == STATUS_BUFFER_TOO_SMALL ? STATUS_SUCCESS : status;
    }
}

static NTSTATUS hand(PRTL_QUERY_REGISTRY_TABLE entry, PWSTR name, ULONG type,
    PVOID data, ULONG bytes, PVOID context, PVOID environment)
{
#ifdef WK_REG_VMM95
    if (reg95Behavior() && environment && type == WK_REG_EXPAND_SZ &&
        !(entry->Flags & RTL_QUERY_REGISTRY_NOEXPAND)) {
        PWSTR expanded = NULL;
        ULONG expandedBytes;
        NTSTATUS status = reg95Expand(data, bytes, environment, &expanded, &expandedBytes);
        if (!NT_SUCCESS(status)) return status;
        status = handUnexpanded(entry, name, WK_REG_SZ, expanded, expandedBytes, context);
        regFree(expanded);
        return status;
    }
#else
    (void)environment;
#endif
    return handUnexpanded(entry, name, type, data, bytes, context);
}

static NTSTATUS queryOne(PRTL_QUERY_REGISTRY_TABLE entry, HANDLE key, BOOLEAN haveKey, PVOID context,
    PVOID environment)
{
    UNICODE_STRING name;
    PWSTR wideName = (PWSTR)entry->Name;
    ULONG type = 0, bytes = 0, needed = 0;
    PVOID data = NULL, allocated = NULL;
    NTSTATUS status = regString(entry->Name, &name);
    if (!NT_SUCCESS(status)) return status;
    status = STATUS_OBJECT_NAME_NOT_FOUND;
    if (haveKey) {
        status = regZwQueryValueKey(key, &name, KeyValuePartialInformation, NULL, 0, &needed);
        if (status == STATUS_BUFFER_TOO_SMALL || status == STATUS_BUFFER_OVERFLOW) {
            /* Room for the terminators a string may lack (regNormalize). */
            KEY_VALUE_PARTIAL_INFORMATION *value = regAlloc(needed + 2 * sizeof(WCHAR));
            if (!value) return STATUS_INSUFFICIENT_RESOURCES;
            allocated = value;
            status = regZwQueryValueKey(key, &name, KeyValuePartialInformation, value, needed, &needed);
            if (NT_SUCCESS(status)) {
                type = value->Type;
                bytes = value->DataLength;
                data = value->Data;
                status = regNormalize(type, (PWSTR)data, bytes, &bytes);
                if (!NT_SUCCESS(status)) { regFree(allocated); allocated = NULL; }
            } else { regFree(allocated); allocated = NULL; }
        }
    }
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
        type = entry->DefaultType;
        if (entry->Flags & REG_TYPECHECK) type &= 0x00ffffffUL;
        else if (reg95Behavior()) type &= 0xff;
        if ((entry->Flags & RTL_QUERY_REGISTRY_REQUIRED) && (!reg95Behavior() || type == WK_REG_NONE))
            return status;
        /* TYPECHECK checks a stored value; the caller's own default is
         * applied as given, whatever its type. */
        if (type == WK_REG_NONE) return STATUS_SUCCESS;
        bytes = entry->DefaultLength;
        if (!bytes && entry->DefaultData) {
            if (type == WK_REG_SZ || type == WK_REG_EXPAND_SZ)
                bytes = (regLength(entry->DefaultData) + 1) * sizeof(WCHAR);
            else if (type == WK_REG_MULTI_SZ) {
                PCWSTR p = entry->DefaultData;
                while (*p) p += regLength(p) + 1;
                bytes = (ULONG)((p - (PCWSTR)entry->DefaultData) + 1) * sizeof(WCHAR);
            }
        }
        return hand(entry, wideName, type, entry->DefaultData, bytes, context, environment);
    }
    if (!NT_SUCCESS(status)) return status;
    if ((entry->Flags & REG_TYPECHECK) && type != entry->DefaultType >> 24)
        status = REG_TYPE_MISMATCH;
    else
        status = hand(entry, wideName, type, data, bytes, context, environment);
    regFree(allocated);
    if (NT_SUCCESS(status) && (entry->Flags & RTL_QUERY_REGISTRY_DELETE)) status = regZwDeleteValueKey(key, &name);
    return status;
}

static NTSTATUS queryAll(PRTL_QUERY_REGISTRY_TABLE entry, HANDLE key, BOOLEAN haveKey, PVOID context,
    PVOID environment)
{
    ULONG index = 0;
    BOOLEAN delivered = FALSE;
    NTSTATUS status = STATUS_SUCCESS;
    if (entry->Flags & RTL_QUERY_REGISTRY_NOVALUE) {
        status = entry->QueryRoutine(NULL, 0, NULL, 0, context, entry->EntryContext);
        return reg95Behavior() && status == STATUS_BUFFER_TOO_SMALL ? STATUS_SUCCESS : status;
    }
    if (!haveKey) return reg95Behavior() && (entry->Flags & RTL_QUERY_REGISTRY_REQUIRED) ?
        STATUS_OBJECT_NAME_NOT_FOUND : STATUS_SUCCESS;
    for (;;) {
        ULONG needed = 0;
        KEY_VALUE_BASIC_INFORMATION *value;
        RTL_QUERY_REGISTRY_TABLE named = *entry;
        status = regZwEnumerateValueKey(key, index, KeyValueBasicInformation, NULL, 0, &needed);
        if (status == STATUS_NO_MORE_ENTRIES)
            return reg95Behavior() && !delivered && (entry->Flags & RTL_QUERY_REGISTRY_REQUIRED) ?
                STATUS_OBJECT_NAME_NOT_FOUND : STATUS_SUCCESS;
        if (status != STATUS_BUFFER_OVERFLOW && status != STATUS_BUFFER_TOO_SMALL) return status;
        value = regAlloc(needed + sizeof(WCHAR));
        if (!value) return STATUS_INSUFFICIENT_RESOURCES;
        status = regZwEnumerateValueKey(key, index, KeyValueBasicInformation, value, needed, &needed);
        if (NT_SUCCESS(status)) {
            value->Name[value->NameLength / sizeof(WCHAR)] = 0;
            named.Name = value->Name;
            status = queryOne(&named, key, TRUE, context, environment);
            delivered = TRUE;
        }
        regFree(value);
        if (!NT_SUCCESS(status)) return status;
        if (!(entry->Flags & RTL_QUERY_REGISTRY_DELETE)) ++index;
    }
}
static NTSTATUS NTAPI wvRtlQueryRegistryValues(ULONG relative, PCWSTR path,
    PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    HANDLE base = NULL, current = NULL;
    BOOLEAN haveBase, haveCurrent, owned = FALSE;
    NTSTATUS status;
    PRTL_QUERY_REGISTRY_TABLE entry;
    ACCESS_MASK access = KEY_READ;
    if (!table) return STATUS_INVALID_PARAMETER;
    for (entry = table; entry->QueryRoutine || entry->Name; ++entry)
        if (entry->Flags & RTL_QUERY_REGISTRY_DELETE) access |= KEY_SET_VALUE;
    status = regOpenRelativeAccess(relative, path, FALSE, access, &base);
    haveBase = NT_SUCCESS(status);
    if (!haveBase && (relative & RTL_REGISTRY_OPTIONAL) &&
        (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)) status = STATUS_SUCCESS;
    current = base;
    haveCurrent = haveBase;
    for (; NT_SUCCESS(status) && (table->QueryRoutine || table->Name ||
           (reg95Behavior() && (table->Flags & (RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_SUBKEY)))); ++table) {
        if (reg95Behavior() && (table->Flags & RTL_QUERY_REGISTRY_DIRECT) &&
            (!table->Name || table->QueryRoutine || (table->Flags & RTL_QUERY_REGISTRY_SUBKEY))) {
            status = STATUS_INVALID_PARAMETER;
            break;
        }
        if (reg95Behavior() && (table->Flags & RTL_QUERY_REGISTRY_SUBKEY) && !table->Name) {
            status = STATUS_INVALID_PARAMETER;
            break;
        }
        if (table->Flags & (RTL_QUERY_REGISTRY_TOPKEY | RTL_QUERY_REGISTRY_SUBKEY)) {
            if (owned) regClose(current);
            owned = FALSE;
            current = base;
            haveCurrent = haveBase;
            if ((table->Flags & RTL_QUERY_REGISTRY_SUBKEY) && table->Name) {
                UNICODE_STRING name;
                OBJECT_ATTRIBUTES attributes;
                status = regString(table->Name, &name);
                if (!NT_SUCCESS(status)) break;
                InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, base, NULL);
                status = haveBase ? regZwOpenKey(&current, access, &attributes) : STATUS_OBJECT_NAME_NOT_FOUND;
                haveCurrent = owned = NT_SUCCESS(status);
                if (!haveCurrent && (table->Flags & RTL_QUERY_REGISTRY_REQUIRED)) break;
                /* A missing non-required subkey is the one open failure the
                 * walk continues past; a callback veto or another error ends
                 * the operation with that status. */
                if (!haveCurrent &&
                    (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)) status = STATUS_SUCCESS;
            }
            /* A callback veto or another open error ends the operation with
             * that status; no routine runs. */
            if (!NT_SUCCESS(status)) break;
            if (!reg95Behavior() || (table->Flags & RTL_QUERY_REGISTRY_SUBKEY)) {
                if (table->QueryRoutine) status = queryAll(table, current, haveCurrent, context, environment);
                continue;
            }
        }
        if (!table->Name) {
            if (table->QueryRoutine) status = queryAll(table, current, haveCurrent, context, environment);
        } else status = queryOne(table, current, haveCurrent, context, environment);
    }
    if (owned) regClose(current);
    if (haveBase && !(relative & RTL_REGISTRY_HANDLE)) regClose(base);
    return status;
}

#undef reg95Behavior
