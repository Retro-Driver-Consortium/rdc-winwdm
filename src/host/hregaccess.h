/* NT host registry access and handle ownership (record 0098).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_REG_ACCESS_H
#define WH_REG_ACCESS_H

static NTSTATUS ntRegPath(ULONG relative, PCWSTR path, ULONG extra, POOL_TYPE pool,
                          PWSTR *result, ULONG *pathBytes)
{
    static const char *const roots[] = {
        "", "\\Registry\\Machine\\System\\CurrentControlSet\\Services",
        "\\Registry\\Machine\\System\\CurrentControlSet\\Control",
        "\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion",
        "\\Registry\\Machine\\Hardware\\DeviceMap"
    };
    char user[128];
    ULONG base = relative & ~(RTL_REGISTRY_OPTIONAL | RTL_REGISTRY_HANDLE);
    ULONG chars, n, i, bytes;
    BOOLEAN separator;
    const char *prefix;
    PWSTR buffer;
    NTSTATUS status;
    if (base == RTL_REGISTRY_USER) {
        status = ntRegUserRoot(user, sizeof(user));
        if (!NT_SUCCESS(status)) return status;
        prefix = user;
    } else if (base < sizeof(roots) / sizeof(roots[0])) {
        prefix = roots[base];
    } else {
        return STATUS_INVALID_PARAMETER;
    }
    chars = regLength(path);
    if (chars > 0x7f00) return STATUS_NAME_TOO_LONG;
    for (n = 0; prefix[n]; ++n) {}
    separator = base && chars && *path != '\\';
    bytes = ((n + separator + chars + 1) * sizeof(WCHAR) + 3) & ~3UL;
    if (extra > ~(ULONG)0 - bytes) return STATUS_INSUFFICIENT_RESOURCES;
    buffer = regAllocPool(pool, bytes + extra);
    if (!buffer) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < n; ++i) buffer[i] = (UCHAR)prefix[i];
    if (separator) buffer[n++] = '\\';
    for (i = 0; i < chars; ++i) buffer[n++] = path[i];
    buffer[n] = 0;
    *result = buffer;
    *pathBytes = bytes;
    return STATUS_SUCCESS;
}

static NTSTATUS ntRegOpenPath(PCWSTR path, BOOLEAN create, ACCESS_MASK access, PHANDLE key)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    NTSTATUS status = regString(path, &name);
    if (!NT_SUCCESS(status)) return status;
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (create) return regZwCreateKey(key, access, &attributes, 0, NULL, 0, NULL);
    return regZwOpenKey(key, access, &attributes);
}

static NTSTATUS ntRegOpen(ULONG relative, PCWSTR path, BOOLEAN create,
                          ACCESS_MASK access, PHANDLE key)
{
    PWSTR buffer;
    ULONG pathBytes;
    NTSTATUS status;
    if (relative & RTL_REGISTRY_HANDLE) {
        *key = (HANDLE)path;
        return STATUS_SUCCESS;
    }
    status = ntRegPath(relative, path, 0, NonPagedPool, &buffer, &pathBytes);
    if (!NT_SUCCESS(status)) return status;
    status = ntRegOpenPath(buffer, create, access, key);
    regFree(buffer);
    return status;
}

typedef struct {
    PWSTR Path;
    UNICODE_STRING Name;
    BOOLEAN Write;
    ULONG Type, Bytes;
    PVOID Data;
} NT_REG_CHANGE;

static NTSTATUS ntRegApplyChange(NT_REG_CHANGE *change, HANDLE key)
{
    if (change->Write)
        return regZwSetValueKey(key, &change->Name, 0, change->Type, change->Data, change->Bytes);
    return regZwDeleteValueKey(key, &change->Name);
}

static NTSTATUS ntRegChangeInSystem(PVOID context)
{
    NT_REG_CHANGE *change = context;
    HANDLE key;
    NTSTATUS status = ntRegOpenPath(change->Path, change->Write, KEY_SET_VALUE, &key);
    if (!NT_SUCCESS(status)) return status;
    status = ntRegApplyChange(change, key);
    regClose(key);
    return status;
}

static NTSTATUS ntRegChange(ULONG relative, PCWSTR path, PCWSTR value,
                            BOOLEAN write, ULONG type, PVOID data, ULONG bytes)
{
    NT_REG_CHANGE change;
    ULONG pathBytes, nameBytes;
    NTSTATUS status = regString(value, &change.Name);
    if (!NT_SUCCESS(status)) return status;
    change.Write = write;
    change.Type = type;
    change.Bytes = bytes;
    change.Data = data;
    if (relative & RTL_REGISTRY_HANDLE) return ntRegApplyChange(&change, (HANDLE)path);

    /* Resolve a USER path while the caller's token is still current. */
    nameBytes = (change.Name.Length + sizeof(WCHAR) + 3) & ~3UL;
    if (bytes > ~(ULONG)0 - nameBytes) return STATUS_INSUFFICIENT_RESOURCES;
    if (bytes && !data) return STATUS_INVALID_PARAMETER;
    status = ntRegPath(relative, path, nameBytes + bytes, regPassivePool(), &change.Path, &pathBytes);
    if (!NT_SUCCESS(status)) return status;
    change.Name.Buffer = (PWSTR)((PUCHAR)change.Path + pathBytes);
    if (change.Name.Length) regCopy(change.Name.Buffer, value, change.Name.Length);
    change.Name.Buffer[change.Name.Length / sizeof(WCHAR)] = 0;
    change.Data = (PUCHAR)change.Name.Buffer + nameBytes;
    if (bytes) regCopy(change.Data, data, bytes);
    status = WhRunInSystemWithCaller(ntRegChangeInSystem, &change);
    regFree(change.Path);
    return status;
}

typedef struct {
    PVOID Object;
    PUNICODE_STRING Name;
    PUNICODE_STRING Path;
} NT_REG_DELETE;

static NTSTATUS ntRegDeleteInSystem(PVOID context)
{
    NT_REG_DELETE *deleteValue = context;
    HANDLE key;
    NTSTATUS status;
    if (deleteValue->Path) {
        OBJECT_ATTRIBUTES attributes;
        /* Each open by name makes a new key object, so the result cannot be
         * compared with the walk's object. Another thread that deletes the
         * key and creates one of the same name between the capture and this
         * open makes the deletion reach that key (record 0098). */
        InitializeObjectAttributes(&attributes, deleteValue->Path, OBJ_CASE_INSENSITIVE, NULL, NULL);
        status = regZwOpenKey(&key, KEY_SET_VALUE, &attributes);
    } else {
        status = ntRegOpenObject(deleteValue->Object, &key);
    }
    if (!NT_SUCCESS(status)) return status;
    status = regZwDeleteValueKey(key, deleteValue->Name);
    if (deleteValue->Path) regClose(key);
    else ZwClose(key);
    return status;
}

static NTSTATUS ntRegCaptureKeyName(PVOID object, PUNICODE_STRING *path)
{
    ULONG bytes = 0;
    NTSTATUS status = ntRegQueryObjectName(object, NULL, 0, &bytes);
    if (status != STATUS_INFO_LENGTH_MISMATCH && status != STATUS_BUFFER_TOO_SMALL &&
        status != STATUS_BUFFER_OVERFLOW)
        return NT_SUCCESS(status) ? STATUS_OBJECT_NAME_INVALID : status;
    if (bytes < sizeof(**path)) return STATUS_OBJECT_NAME_INVALID;
    *path = regAllocPool(regPassivePool(), bytes);
    if (!*path) return STATUS_INSUFFICIENT_RESOURCES;
    status = ntRegQueryObjectName(object, *path, bytes, &bytes);
    if (NT_SUCCESS(status) && (!(*path)->Length || !(*path)->Buffer ||
                             (*path)->Buffer[0] != '\\'))
        return STATUS_OBJECT_NAME_INVALID;
    return status;
}

static NTSTATUS ntRegDeleteWalkValue(HANDLE key, PUNICODE_STRING name, BOOLEAN borrowed, PVOID expected)
{
    NT_REG_DELETE deleteValue = { NULL, NULL, NULL };
    PVOID object;
    NTSTATUS status;
    if (borrowed) return regZwDeleteValueKey(key, name);

    /* A callback may have closed and recycled the caller's walk handle. */
    status = ntRegReference(key, &object);
    if (NT_SUCCESS(status)) {
        if (object != expected) status = STATUS_INVALID_HANDLE;
        regRelease(object);
    }
    if (status == STATUS_INVALID_HANDLE || status == STATUS_OBJECT_TYPE_MISMATCH) {
        ntRegLogIdentityMismatch();
        return STATUS_INVALID_HANDLE;
    }
    if (!NT_SUCCESS(status)) return status;
    deleteValue.Object = expected;
    deleteValue.Name = name;
    /* NT 3.1's pointer open asks the key for security under the object
     * type mutex. Capture the name before dispatch, while still in the caller. */
    if (WhNtVersion == 0x0310)
        status = ntRegCaptureKeyName(deleteValue.Object, &deleteValue.Path);
    if (NT_SUCCESS(status)) status = WhRunInSystemWithCaller(ntRegDeleteInSystem, &deleteValue);
    regFree(deleteValue.Path);
    return status;
}
#endif
