/* The NT host's table walk for RtlQueryRegistryValues while a registry
 * callback is registered (design record 0066). While none is, the system's
 * own routine serves; this walk stands in for it so that every Zw call stays
 * visible, and it follows what the system's routine does on NT 3.x/4.0 as the
 * guest battery of qa/qrv_vectors.h recorded it, not the VMM's walk in
 * kernel/wdmregrtl.h. Included after wdmregrtl.h, whose primitives it uses.
 *
 * What the readings showed (qa/qrv_vectors.h; each rule has its vector):
 *   - a table ends at the first entry with no routine and neither SUBKEY nor
 *     DIRECT (vector 18); DIRECT with no name or with a routine is
 *     STATUS_INVALID_PARAMETER (19, 20, 39)
 *   - SUBKEY only selects the key for the entries after it and a missing
 *     subkey ends the call with STATUS_OBJECT_NAME_NOT_FOUND, required or
 *     not (6, 7); TOPKEY entries then query their value like any other (3)
 *   - a missing value takes its default, and only a missing value with no
 *     default type is an error when REQUIRED (5, 8); defaults of string type
 *     with length 0 take their own length (48, 54)
 *   - the routine gets the value's name as stored (9), data as stored (68,
 *     69), REG_NONE values are skipped (72, 99), REG_MULTI_SZ is split into
 *     one REG_SZ call per string with the list's last terminator left out
 *     (63, 65), or passed whole with one more terminator under NOEXPAND
 *     (64, 66)
 *   - DIRECT strings: Length is the byte count less one WCHAR, as stored (111);
 *     a given buffer too small is STATUS_BUFFER_TOO_SMALL (106); REG_MULTI_SZ
 *     fills an array of UNICODE_STRING, one per string (114, 116)
 *   - an unnamed entry enumerates the key's values (1), NOVALUE calls once with
 *     no value (2); DELETE removes each value after its call (12, 13, 35)
 *   - ABSOLUTE paths need their leading backslash (24, 31); an optional or
 *     missing key is STATUS_OBJECT_NAME_NOT_FOUND (22, 23)
 * What the readings could not give: REG_EXPAND_SZ. The system's routine
 * faulted (c0000005) on the guests' system threads, with an environment or
 * without, so this walk expands against the environment the caller gives and
 * leaves the string as stored, typed REG_SZ, where it gives none.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_HREGNT_H
#define WK_HREGNT_H

#define NTQ_EXTRA (2 * sizeof(WCHAR))
#define NTQ_LIMIT 0x1000000UL /* the largest value or string the walk takes in */
#define NTQ_READ_RETRIES 3

/* NT 4.0 delivers a REG_MULTI_SZ list that starts with the empty string as
 * one empty string; NT 3.51 delivers nothing (vectors 65, 117 to 119). The
 * including file says which system this is. */
#ifndef NTQ_EMPTY_FIRST
#define NTQ_EMPTY_FIRST (WhNtVersion >= 0x0400)
#endif
static BOOLEAN ntqMoreStrings(const WCHAR *item, ULONG at, ULONG bytes)
{
    /* Only a first string may be empty (vector 65 is all the system was read on). */
    return (at + 1) * sizeof(WCHAR) < bytes && (item[at] || (NTQ_EMPTY_FIRST && !at));
}

typedef struct {
    PWSTR Name;       /* NUL-ended copy of the value's name, or NULL */
    ULONG Type, Bytes;
    PVOID Data;       /* Bytes long, zeros after it (NTQ_EXTRA) */
    PVOID Block;      /* what to free */
} NTQ_VALUE;

static WCHAR ntqUpper(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 'a' + 'A') : c; }

/* %NAME% against an environment block ("NAME=value" strings, an empty one
 * ends it); a name it lacks, or a lone percent sign, stays as written.
 * Returns a block with the result and its byte length, NUL-ended. */
static PWSTR ntqExpand(const WCHAR *environment, const WCHAR *text, ULONG bytes, PULONG outBytes)
{
    ULONG chars = bytes / sizeof(WCHAR), i = 0, n = 0, capacity;
    PWSTR out = NULL;
    if (bytes > NTQ_LIMIT) return NULL;
    capacity = chars * 2 + 64;
    for (;;) {
        PWSTR grown = regAlloc(capacity * sizeof(WCHAR));
        if (!grown) { if (out) regFree(out); return NULL; }
        if (out) regFree(out);
        out = grown;
        n = 0; i = 0;
        while (i < chars && text[i]) {
            ULONG close = 0, k;
            const WCHAR *value = NULL;
            ULONG valueChars = 0;
            if (text[i] == '%') {
                for (k = i + 1; k < chars && text[k]; ++k) if (text[k] == '%') { close = k; break; }
                if (close > i + 1) {
                    const WCHAR *entry;
                    for (entry = environment; *entry;) {
                        ULONG j = 0, len = close - i - 1;
                        ULONG entryChars = regLength(entry);
                        /* At the cap, regLength has not found the next entry. */
                        if (entryChars == 0x8000) { regFree(out); return NULL; }
                        if (len < entryChars && entry[len] == '=') {
                            while (j < len && ntqUpper(entry[j]) == ntqUpper(text[i + 1 + j])) ++j;
                            if (j == len) {
                                value = entry + len + 1;
                                valueChars = entryChars - len - 1;
                                break;
                            }
                        }
                        entry += entryChars + 1;
                    }
                }
            }
            if (value) {
                if (n + valueChars + 2 > capacity) { capacity = (n + valueChars + chars + 8) * 2; goto again; }
                for (k = 0; k < valueChars; ++k) out[n++] = value[k];
                i = close + 1;
            } else {
                if (n + 3 > capacity) { capacity = capacity * 2; goto again; }
                out[n++] = text[i++];
            }
        }
        out[n++] = 0;
        *outBytes = n * sizeof(WCHAR);
        return out;
    again: ;
    }
}

static VOID ntqFree(NTQ_VALUE *value)
{
    if (value->Block) regFree(value->Block);
    if (value->Name) regFree(value->Name);
    value->Block = NULL; value->Name = NULL;
}

/* Hand one value (name, type, data) to its entry: the routine or DIRECT. */
static NTSTATUS ntqDeliver(PRTL_QUERY_REGISTRY_TABLE entry, PWSTR name, ULONG type, PVOID data,
    ULONG bytes, PVOID context, PVOID environment)
{
    PWSTR expanded = NULL;
    BOOLEAN multi, noexpand = (entry->Flags & RTL_QUERY_REGISTRY_NOEXPAND) != 0;
    NTSTATUS status = STATUS_SUCCESS;
    if (type == WK_REG_NONE) return STATUS_SUCCESS;
    if (!data) bytes = 0;               /* a default with no data: nothing to copy, nothing after it */
    if (type == WK_REG_EXPAND_SZ && !noexpand && data) {
        if (environment) {
            ULONG n;
            expanded = ntqExpand(environment, data, bytes, &n);
            if (!expanded) return STATUS_INSUFFICIENT_RESOURCES;
            data = expanded; bytes = n;
        }
        type = WK_REG_SZ;
    }
    multi = type == WK_REG_MULTI_SZ;
    if (multi && noexpand && data) bytes += sizeof(WCHAR); /* the room after the data is zero */
    if (entry->Flags & RTL_QUERY_REGISTRY_DIRECT) {
        if (regIsString(type)) {
            PUNICODE_STRING target = entry->EntryContext;
            if (multi && !noexpand) {
                const WCHAR *item = data;
                ULONG total = bytes / sizeof(WCHAR), at = 0;
                while (ntqMoreStrings(item, at, bytes)) {
                    ULONG chars = 0, size;
                    while (at + chars < total && item[at + chars]) ++chars;
                    size = (chars + 1) * sizeof(WCHAR);
                    if (size > 0xfffe) { status = STATUS_BUFFER_TOO_SMALL; break; }
                    if (!target->Buffer) {
                        target->Buffer = regAlloc(size);
                        if (!target->Buffer) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
                        target->MaximumLength = (USHORT)size;
                    } else if (size > target->MaximumLength) { status = STATUS_BUFFER_TOO_SMALL; break; }
                    regCopy(target->Buffer, item + at, size);
                    target->Length = (USHORT)(chars * sizeof(WCHAR));
                    at += chars + 1;
                    ++target;
                }
            } else {
                ULONG room = bytes ? bytes : sizeof(WCHAR);
                if (bytes > 0xfffe) status = STATUS_BUFFER_TOO_SMALL;
                else if (!target->Buffer) {
                    target->Buffer = regAlloc(room);
                    if (!target->Buffer) status = STATUS_INSUFFICIENT_RESOURCES;
                    else target->MaximumLength = (USHORT)room;
                } else if (bytes > target->MaximumLength) status = STATUS_BUFFER_TOO_SMALL;
                if (NT_SUCCESS(status)) {
                    if (bytes) regCopy(target->Buffer, data, bytes);
                    target->Length = (USHORT)(bytes >= sizeof(WCHAR) ? bytes - sizeof(WCHAR) : 0);
                }
            }
        } else if (bytes <= sizeof(ULONG)) {
            if (bytes) regCopy(entry->EntryContext, data, bytes);
        } else {
            LONG size = *(PLONG)entry->EntryContext;
            if (size < 0) {
                if ((ULONG)0 - (ULONG)size < bytes) status = STATUS_BUFFER_TOO_SMALL;
                else regCopy(entry->EntryContext, data, bytes);
            } else {
                PULONG header = entry->EntryContext;
                if ((ULONG)size < 2 * sizeof(ULONG) || bytes > (ULONG)size - 2 * sizeof(ULONG)) status = STATUS_BUFFER_TOO_SMALL;
                else { header[0] = bytes; header[1] = type; regCopy(header + 2, data, bytes); }
            }
        }
    } else if (multi && !noexpand) {
        const WCHAR *item = data;
        ULONG total = bytes / sizeof(WCHAR), at = 0;
        while (ntqMoreStrings(item, at, bytes) && NT_SUCCESS(status)) {
            ULONG chars = 0;
            while (at + chars < total && item[at + chars]) ++chars;
            status = entry->QueryRoutine(name, WK_REG_SZ, (PVOID)(item + at), (chars + 1) * sizeof(WCHAR),
                context, entry->EntryContext);
            at += chars + 1;
        }
    } else {
        status = entry->QueryRoutine(name, type, data, bytes, context, entry->EntryContext);
    }
    if (expanded) regFree(expanded);
    return status;
}

/* One value of a key by its name, or by index, as the Full information. */
static NTSTATUS ntqRead(HANDLE key, PCWSTR name, ULONG index, NTQ_VALUE *value)
{
    UNICODE_STRING text = { 0, 0, NULL };
    ULONG needed = 0, i, attempt;
    NTSTATUS status;
    KEY_VALUE_FULL_INFORMATION *info;
    PUCHAR block;
    value->Name = NULL; value->Block = NULL; value->Data = NULL; value->Type = value->Bytes = 0;
    if (name) {
        status = regString(name, &text);
        if (!NT_SUCCESS(status)) return status;
        status = regZwQueryValueKey(key, &text, KeyValueFullInformation, NULL, 0, &needed);
    } else {
        status = regZwEnumerateValueKey(key, index, KeyValueFullInformation, NULL, 0, &needed);
    }
    if (status != STATUS_BUFFER_TOO_SMALL && status != STATUS_BUFFER_OVERFLOW) return NT_SUCCESS(status) ? STATUS_UNSUCCESSFUL : status;
    for (attempt = 0;; ++attempt) {
        ULONG supplied = needed;
        /* A value is a driver parameter, not a file: bound the allocation. */
        if (supplied > NTQ_LIMIT) return STATUS_INSUFFICIENT_RESOURCES;
        block = regAlloc(supplied + NTQ_EXTRA + sizeof(WCHAR));
        if (!block) return STATUS_INSUFFICIENT_RESOURCES;
        for (i = 0; i < supplied + NTQ_EXTRA + sizeof(WCHAR); ++i) block[i] = 0;
        info = (KEY_VALUE_FULL_INFORMATION *)block;
        if (name) status = regZwQueryValueKey(key, &text, KeyValueFullInformation, info, supplied, &needed);
        else status = regZwEnumerateValueKey(key, index, KeyValueFullInformation, info, supplied, &needed);
        if (status == STATUS_SUCCESS && needed >= 20 && needed <= supplied) break;
        regFree(block);
        if (status != STATUS_BUFFER_TOO_SMALL && status != STATUS_BUFFER_OVERFLOW)
            return NT_SUCCESS(status) ? STATUS_UNSUCCESSFUL : status;
        if (attempt == NTQ_READ_RETRIES || needed <= supplied) return STATUS_UNSUCCESSFUL;
    }
    if (info->NameLength > needed || 20 + info->NameLength > needed ||
        (info->DataLength && (info->DataOffset > needed || info->DataLength > needed - info->DataOffset))) {
        regFree(block);
        return STATUS_UNSUCCESSFUL;
    }
    value->Block = block;
    /* A copy: the name's end can run straight into the data. */
    value->Name = regAlloc(info->NameLength + sizeof(WCHAR));
    if (!value->Name) { regFree(block); value->Block = NULL; return STATUS_INSUFFICIENT_RESOURCES; }
    regCopy(value->Name, info->Name, info->NameLength);
    value->Name[info->NameLength / sizeof(WCHAR)] = 0;
    value->Type = info->Type;
    value->Bytes = info->DataLength;
    /* An empty value's offset may lie past the reply; use the zero-filled tail. */
    value->Data = block + (info->DataLength ? info->DataOffset : needed);
    return STATUS_SUCCESS;
}

/* A default's length: given, or for a string type its own, up to and
 * including the terminator (the list's last one for REG_MULTI_SZ). */
static ULONG ntqDefaultBytes(PRTL_QUERY_REGISTRY_TABLE entry)
{
    ULONG bytes = entry->DefaultLength;
    if (bytes || !entry->DefaultData) return bytes;
    if (entry->DefaultType == WK_REG_SZ || entry->DefaultType == WK_REG_EXPAND_SZ)
        return (regLength(entry->DefaultData) + 1) * sizeof(WCHAR);
    if (entry->DefaultType == WK_REG_MULTI_SZ) {
        PCWSTR p = entry->DefaultData;
        while (*p) p += regLength(p) + 1;
        return (ULONG)((p - (PCWSTR)entry->DefaultData) + 1) * sizeof(WCHAR);
    }
    return 0;
}

static NTSTATUS ntqQueryValue(PRTL_QUERY_REGISTRY_TABLE entry, HANDLE key, PVOID context, PVOID environment)
{
    NTQ_VALUE value;
    NTSTATUS status = ntqRead(key, entry->Name, 0, &value);
    if (NT_SUCCESS(status)) {
        UNICODE_STRING name;
        status = ntqDeliver(entry, value.Name, value.Type, value.Data, value.Bytes, context, environment);
        if (NT_SUCCESS(status) && (entry->Flags & RTL_QUERY_REGISTRY_DELETE) && regString(value.Name, &name) == STATUS_SUCCESS)
            status = regZwDeleteValueKey(key, &name);
        ntqFree(&value);
        return status;
    }
    if (status != STATUS_OBJECT_NAME_NOT_FOUND) return status;
    if (entry->DefaultType != WK_REG_NONE) {
        ULONG bytes = ntqDefaultBytes(entry);
        PVOID copy = NULL;
        /* The data is the caller's, with nothing known after it: hand over a copy that has the zeros a stored value has. */
        if (entry->DefaultData && bytes <= NTQ_LIMIT) {
            ULONG i;
            copy = regAlloc(bytes + NTQ_EXTRA);
            if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
            regCopy(copy, entry->DefaultData, bytes);
            for (i = 0; i < NTQ_EXTRA; ++i) ((PUCHAR)copy)[bytes + i] = 0;
        } else if (entry->DefaultData) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        status = ntqDeliver(entry, (PWSTR)entry->Name, entry->DefaultType, copy, bytes, context, environment);
        if (copy) regFree(copy);
        return status;
    }
    return (entry->Flags & RTL_QUERY_REGISTRY_REQUIRED) ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_SUCCESS;
}

static NTSTATUS ntqEnumerate(PRTL_QUERY_REGISTRY_TABLE entry, HANDLE key, PVOID context, PVOID environment)
{
    ULONG index = 0;
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN any = FALSE;
    if (entry->Flags & RTL_QUERY_REGISTRY_NOVALUE)
        return entry->QueryRoutine(NULL, 0, NULL, 0, context, entry->EntryContext);
    for (;;) {
        NTQ_VALUE value;
        UNICODE_STRING name;
        status = ntqRead(key, NULL, index, &value);
        if (status == STATUS_NO_MORE_ENTRIES) { status = any || !(entry->Flags & RTL_QUERY_REGISTRY_REQUIRED) ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND; break; }
        if (!NT_SUCCESS(status)) break;
        any = TRUE;
        status = ntqDeliver(entry, value.Name, value.Type, value.Data, value.Bytes, context, environment);
        if (NT_SUCCESS(status) && (entry->Flags & RTL_QUERY_REGISTRY_DELETE)) {
            /* The value must go, or the same index would come back for ever. */
            status = regString(value.Name, &name);
            if (NT_SUCCESS(status)) status = regZwDeleteValueKey(key, &name);
        } else ++index;
        ntqFree(&value);
        if (!NT_SUCCESS(status)) break;
    }
    return status;
}

static NTSTATUS NTAPI ntRtlQueryRegistryValues(ULONG relative, PCWSTR path,
    PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    HANDLE base = NULL, current;
    BOOLEAN owned = FALSE;
    NTSTATUS status;
    if (!table) return STATUS_INVALID_PARAMETER;
    if (!(relative & RTL_REGISTRY_HANDLE) && !(relative & ~RTL_REGISTRY_OPTIONAL) &&
        (!path || path[0] != '\\')) return STATUS_OBJECT_PATH_SYNTAX_BAD;
    /* The system gives an optional key no more than a plain one (vector 23). */
    status = regOpenRelative(relative & ~RTL_REGISTRY_OPTIONAL, path, FALSE, &base);
    if (!NT_SUCCESS(status)) return status;
    current = base;
    for (; NT_SUCCESS(status) &&
           (table->QueryRoutine || (table->Flags & (RTL_QUERY_REGISTRY_SUBKEY | RTL_QUERY_REGISTRY_DIRECT))); ++table) {
        if ((table->Flags & RTL_QUERY_REGISTRY_DIRECT) && (!table->Name || table->QueryRoutine)) {
            status = STATUS_INVALID_PARAMETER;
            break;
        }
        if (table->Flags & (RTL_QUERY_REGISTRY_TOPKEY | RTL_QUERY_REGISTRY_SUBKEY)) {
            if (owned) regClose(current);
            owned = FALSE;
            current = base;
        }
        if (table->Flags & RTL_QUERY_REGISTRY_SUBKEY) {
            UNICODE_STRING name;
            OBJECT_ATTRIBUTES attributes;
            status = table->Name ? regString(table->Name, &name) : STATUS_INVALID_PARAMETER;
            if (!NT_SUCCESS(status)) break;
            InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, base, NULL);
            status = regZwOpenKey(&current, KEY_READ, &attributes);
            if (!NT_SUCCESS(status)) { current = base; break; }
            owned = TRUE;
            continue;
        }
        if (!table->Name) status = ntqEnumerate(table, current, context, environment);
        else status = ntqQueryValue(table, current, context, environment);
    }
    if (owned) regClose(current);
    if (!(relative & RTL_REGISTRY_HANDLE)) regClose(base);
    return status;
}
#endif
