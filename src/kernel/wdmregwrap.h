/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* Registry notifications around the backend's raw Zw operations. The
 * name hook constructs the name for XP's pre/post structures. With no
 * routine registered each wrapper is the raw call alone. */
static NTSTATUS NTAPI regZwDeleteKey(HANDLE handle)
{
    BOOLEAN watched = regWatched();
    PVOID object = watched ? regObject(handle) : NULL;
    WK_REG_OBJECT information = { object };
    NTSTATUS status;
    if (!watched) return rawZwDeleteKey(handle);
    if (!object) return STATUS_INVALID_HANDLE;
    status = regNotify(0, &information);
    if (NT_SUCCESS(status)) status = rawZwDeleteKey(handle);
    regRelease(object);
    return status;
}

static NTSTATUS NTAPI regZwSetValueKey(HANDLE handle, PUNICODE_STRING name, ULONG title, ULONG type, PVOID data, ULONG bytes)
{
    BOOLEAN watched = regWatched();
    PVOID object = watched ? regObject(handle) : NULL;
    WK_REG_SET information = { object, name, title, type, data, bytes };
    NTSTATUS status;
    if (!watched) return rawZwSetValueKey(handle, name, title, type, data, bytes);
    if (!object) return STATUS_INVALID_HANDLE;
    status = regNotify(1, &information);
    if (NT_SUCCESS(status)) status = rawZwSetValueKey(handle, name, title, type, data, bytes);
    regRelease(object);
    return status;
}

static NTSTATUS NTAPI regZwDeleteValueKey(HANDLE handle, PUNICODE_STRING name)
{
    BOOLEAN watched = regWatched();
    PVOID object = watched ? regObject(handle) : NULL;
    WK_REG_DELETE_VALUE information = { object, name };
    NTSTATUS status;
    if (!watched) return rawZwDeleteValueKey(handle, name);
    if (!object) return STATUS_INVALID_HANDLE;
    status = regNotify(2, &information);
    if (NT_SUCCESS(status)) status = rawZwDeleteValueKey(handle, name);
    regRelease(object);
    return status;
}

static NTSTATUS NTAPI regZwEnumerateKey(HANDLE handle, ULONG index, KEY_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result)
{
    BOOLEAN watched = regWatched();
    PVOID object = watched ? regObject(handle) : NULL;
    WK_REG_ENUM information = { object, index, kind, buffer, length, result };
    NTSTATUS status;
    if (!watched) return rawZwEnumerateKey(handle, index, kind, buffer, length, result);
    if (!object) return STATUS_INVALID_HANDLE;
    status = regNotify(5, &information);
    if (NT_SUCCESS(status)) status = rawZwEnumerateKey(handle, index, kind, buffer, length, result);
    regRelease(object);
    return status;
}

static NTSTATUS NTAPI regZwEnumerateValueKey(HANDLE handle, ULONG index, KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result)
{
    BOOLEAN watched = regWatched();
    PVOID object = watched ? regObject(handle) : NULL;
    WK_REG_ENUM information = { object, index, kind, buffer, length, result };
    NTSTATUS status;
    if (!watched) return rawZwEnumerateValueKey(handle, index, kind, buffer, length, result);
    if (!object) return STATUS_INVALID_HANDLE;
    status = regNotify(6, &information);
    if (NT_SUCCESS(status)) status = rawZwEnumerateValueKey(handle, index, kind, buffer, length, result);
    regRelease(object);
    return status;
}

static NTSTATUS NTAPI regZwQueryKey(HANDLE handle, KEY_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result)
{
    BOOLEAN watched = regWatched();
    PVOID object = watched ? regObject(handle) : NULL;
    WK_REG_QUERY information = { object, kind, buffer, length, result };
    NTSTATUS status;
    if (!watched) return rawZwQueryKey(handle, kind, buffer, length, result);
    if (!object) return STATUS_INVALID_HANDLE;
    status = regNotify(7, &information);
    if (NT_SUCCESS(status)) status = rawZwQueryKey(handle, kind, buffer, length, result);
    regRelease(object);
    return status;
}

static NTSTATUS NTAPI regZwQueryValueKey(HANDLE handle, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result)
{
    BOOLEAN watched = regWatched();
    PVOID object = watched ? regObject(handle) : NULL;
    WK_REG_QUERY_VALUE information = { object, name, kind, buffer, length, result };
    NTSTATUS status;
    if (!watched) return rawZwQueryValueKey(handle, name, kind, buffer, length, result);
    if (!object) return STATUS_INVALID_HANDLE;
    status = regNotify(8, &information);
    if (NT_SUCCESS(status)) status = rawZwQueryValueKey(handle, name, kind, buffer, length, result);
    regRelease(object);
    return status;
}

static NTSTATUS NTAPI regZwOpenKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    UNICODE_STRING name;
    WK_REG_PRE pre;
    WK_REG_POST post;
    NTSTATUS status;
    if (!regWatched()) return rawZwOpenKey(result, access, attributes);
    if (!result || !attributes) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    status = regName(attributes, &name);
    if (!NT_SUCCESS(status)) return status;
    pre.CompleteName = &name;
    status = regNotify(12, &pre);
    if (NT_SUCCESS(status)) {
        status = rawZwOpenKey(result, access, attributes);
        post.CompleteName = &name;
        post.Object = NT_SUCCESS(status) ? regObject(*result) : NULL;
        post.Status = status;
        regNotify(13, &post);
        if (post.Object) regRelease(post.Object);
    }
    regFree(name.Buffer);
    return status;
}

static NTSTATUS NTAPI regZwCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, ULONG title, PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    UNICODE_STRING name;
    WK_REG_PRE pre;
    WK_REG_POST post;
    NTSTATUS status;
    if (!regWatched()) return rawZwCreateKey(result, access, attributes, title, className, options, disposition);
    if (!result || !attributes) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    status = regName(attributes, &name);
    if (!NT_SUCCESS(status)) return status;
    pre.CompleteName = &name;
    status = regNotify(10, &pre);
    if (NT_SUCCESS(status)) {
        status = rawZwCreateKey(result, access, attributes, title, className, options, disposition);
        post.CompleteName = &name;
        post.Object = NT_SUCCESS(status) ? regObject(*result) : NULL;
        post.Status = status;
        regNotify(11, &post);
        if (post.Object) regRelease(post.Object);
    }
    regFree(name.Buffer);
    return status;
}

