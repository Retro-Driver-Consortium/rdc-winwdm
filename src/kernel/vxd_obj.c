/* Stage 2 of the VMM backend: objects, handles, the name space, callback
 * objects and the debug output (design record 0004, section 3.4).
 *
 * Every object stage 2 makes carries a header before its body, so that
 * ObfReferenceObject and ObfDereferenceObject can tell it from memory a
 * driver owns (those calls ignore an address without the header).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include "vxd_host.h"

#define WK_OBJECT_SIGNATURE 0x6a624f57UL   /* "WObj" */
#define WK_HANDLES 512

typedef struct {
    ULONG Signature;
    volatile LONG References;
    UCHAR Kind;
    VOID (*Remove)(PVOID body);
#ifdef WK_HOST_TEST
    ULONG_PTR Pad;                     /* keeps the body 16-byte aligned on the host */
#endif
} WK_OBJECT_HEADER;

typedef struct _WK_NAME {
    struct _WK_NAME *Next;
    UCHAR Kind;
    PVOID Value;
    UNICODE_STRING Name;
} WK_NAME;

typedef struct {
    UCHAR Kind;
    ULONG_PTR Value;
} WK_HANDLE_ENTRY;

static WK_HANDLE_ENTRY handles[WK_HANDLES];
static WK_NAME *names;

/* ------------------------------------------------------------------ */
/* Objects                                                             */
/* ------------------------------------------------------------------ */

static WK_OBJECT_HEADER *headerOf(PVOID body)
{
    WK_OBJECT_HEADER *header;
    if (!body || (ULONG_PTR)body < sizeof(WK_OBJECT_HEADER)) return NULL;
    header = (WK_OBJECT_HEADER *)body - 1;
    return header->Signature == WK_OBJECT_SIGNATURE ? header : NULL;
}

PVOID WkObjectCreate(ULONG bytes, UCHAR kind, VOID (*remove)(PVOID body))
{
    WK_OBJECT_HEADER *header = WkPoolAllocate(sizeof(WK_OBJECT_HEADER) + bytes);
    if (!header) return NULL;
    header->Signature = WK_OBJECT_SIGNATURE;
    header->References = 1;
    header->Kind = kind;
    header->Remove = remove;
    return header + 1;
}

BOOLEAN WkObjectIs(PVOID body, UCHAR kind)
{
    WK_OBJECT_HEADER *header = headerOf(body);
    return header && (!kind || header->Kind == kind);
}

VOID WkObjectReference(PVOID body)
{
    WK_OBJECT_HEADER *header = headerOf(body);
    ULONG token;
    if (!header) return;
    token = WkPlatDisable();
    ++header->References;
    WkPlatRestore(token);
}

VOID WkObjectDereference(PVOID body)
{
    WK_OBJECT_HEADER *header = headerOf(body);
    ULONG token;
    LONG left;
    if (!header) return;
    token = WkPlatDisable();
    left = --header->References;
    WkPlatRestore(token);
    if (left) return;
    if (header->Remove) header->Remove(body);
    /* A removal routine that took a reference keeps the object, for work it
     * cannot do where the last reference went (vxd_file.c's teardown of a
     * hosted device's file); the next last dereference calls it again. */
    token = WkPlatDisable();
    left = header->References;
    WkPlatRestore(token);
    if (left) return;
    header->Signature = 0;
    WkPoolFree(header);
}

static LONG_PTR FASTCALL obfReferenceObject(PVOID object)
{
    WK_OBJECT_HEADER *header = headerOf(object);
    WkObjectReference(object);
    return header ? header->References : 1;
}

static LONG_PTR FASTCALL obfDereferenceObject(PVOID object)
{
    WK_OBJECT_HEADER *header = headerOf(object);
    LONG left = header ? header->References - 1 : 1;
    WkObjectDereference(object);
    return left;
}

static VOID NTAPI obDereferenceObject(PVOID object) { WkObjectDereference(object); }

static NTSTATUS NTAPI obReferenceObjectByPointer(PVOID object, ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    (void)access; (void)type; (void)mode;
    if (!headerOf(object)) return STATUS_OBJECT_TYPE_MISMATCH;
    WkObjectReference(object);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI obReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, PVOID information)
{
    ULONG_PTR value;
    (void)access; (void)type; (void)mode; (void)information;
    if (!WkHandleLookup(handle, WK_HANDLE_OBJECT, &value)) return STATUS_INVALID_HANDLE;
    WkObjectReference((PVOID)value);
    *object = (PVOID)value;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Handles                                                             */
/* ------------------------------------------------------------------ */

HANDLE WkHandleCreate(UCHAR kind, ULONG_PTR value)
{
    ULONG i, token = WkPlatDisable();
    for (i = 0; i < WK_HANDLES; ++i)
        if (!handles[i].Kind) {
            handles[i].Kind = kind;
            handles[i].Value = value;
            WkPlatRestore(token);
            return (HANDLE)(ULONG_PTR)((i + 1) * 4);
        }
    WkPlatRestore(token);
    WkPlatDebug("WINWDM: handle table full\r\n");
    return NULL;
}

static WK_HANDLE_ENTRY *entryOf(HANDLE handle)
{
    ULONG_PTR value = (ULONG_PTR)handle;
    if (!value || value & 3 || value / 4 > WK_HANDLES) return NULL;
    return &handles[value / 4 - 1];
}

BOOLEAN WkHandleLookup(HANDLE handle, UCHAR kind, ULONG_PTR *value)
{
    WK_HANDLE_ENTRY *entry = entryOf(handle);
    if (!entry || !entry->Kind || (kind && entry->Kind != kind)) return FALSE;
    *value = entry->Value;
    return TRUE;
}

BOOLEAN WkHandleRemove(HANDLE handle, UCHAR *kind, ULONG_PTR *value)
{
    WK_HANDLE_ENTRY *entry = entryOf(handle);
    ULONG token;
    if (!entry) return FALSE;
    token = WkPlatDisable();
    if (!entry->Kind) {
        WkPlatRestore(token);
        return FALSE;
    }
    *kind = entry->Kind;
    *value = entry->Value;
    entry->Kind = 0;
    entry->Value = 0;
    WkPlatRestore(token);
    return TRUE;
}

static VOID directoryClosed(PVOID body);
VOID (*WkObjectHandleClosed)(PVOID body) = NULL;

static NTSTATUS NTAPI zwClose(HANDLE handle)
{
    UCHAR kind;
    ULONG_PTR value;
    if (!WkHandleRemove(handle, &kind, &value)) return STATUS_INVALID_HANDLE;
    if (kind == WK_HANDLE_KEY) WkRegCloseKey(value);
    else if (kind == WK_HANDLE_OBJECT) {
        if (WkObjectIs((PVOID)value, WK_OBJECT_DIRECTORY)) directoryClosed((PVOID)value);
        else if (WkObjectHandleClosed) WkObjectHandleClosed((PVOID)value);
        WkObjectDereference((PVOID)value);
    }
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* The name space                                                      */
/* ------------------------------------------------------------------ */

static WCHAR upper(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 32) : c; }

/* \DosDevices\X and \??\X are one name, as on NT. */
static VOID skipPrefix(PCUNICODE_STRING name, USHORT *start, BOOLEAN *dos)
{
    static const char dosDevices[] = "\\DOSDEVICES\\", query[] = "\\??\\";
    USHORT chars = name->Length / sizeof(WCHAR), i;
    *start = 0;
    *dos = FALSE;
    for (i = 0; dosDevices[i] && i < chars && upper(name->Buffer[i]) == (WCHAR)dosDevices[i]; ++i) ;
    if (!dosDevices[i]) { *start = i; *dos = TRUE; return; }
    for (i = 0; query[i] && i < chars && name->Buffer[i] == (WCHAR)query[i]; ++i) ;
    if (!query[i]) { *start = i; *dos = TRUE; }
}

static BOOLEAN sameName(PCUNICODE_STRING a, PCUNICODE_STRING b)
{
    USHORT sa, sb, i, n;
    BOOLEAN da, db;
    if (!a->Buffer || !b->Buffer) return FALSE;
    skipPrefix(a, &sa, &da);
    skipPrefix(b, &sb, &db);
    if (da != db) return FALSE;
    n = (USHORT)(a->Length / sizeof(WCHAR) - sa);
    if (n != b->Length / sizeof(WCHAR) - sb) return FALSE;
    for (i = 0; i < n; ++i)
        if (upper(a->Buffer[sa + i]) != upper(b->Buffer[sb + i])) return FALSE;
    return TRUE;
}

static WK_NAME *findName(PCUNICODE_STRING name)
{
    WK_NAME *entry;
    for (entry = names; entry; entry = entry->Next)
        if (sameName(&entry->Name, name)) return entry;
    return NULL;
}

static BOOLEAN copyName(PCUNICODE_STRING source, UNICODE_STRING *target)
{
    USHORT i;
    target->Buffer = WkPoolAllocate(source->Length + sizeof(WCHAR));
    if (!target->Buffer) return FALSE;
    for (i = 0; i < source->Length / sizeof(WCHAR); ++i) target->Buffer[i] = source->Buffer[i];
    target->Buffer[i] = 0;
    target->Length = source->Length;
    target->MaximumLength = (USHORT)(source->Length + sizeof(WCHAR));
    return TRUE;
}

NTSTATUS WkNameInsert(PCUNICODE_STRING name, UCHAR kind, PVOID value)
{
    WK_NAME *entry;
    if (!name || !name->Buffer || !name->Length || name->Length % 2) return STATUS_OBJECT_NAME_INVALID;
    if (findName(name)) return STATUS_OBJECT_NAME_COLLISION;
    entry = WkPoolAllocate(sizeof(*entry));
    if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
    if (!copyName(name, &entry->Name)) {
        WkPoolFree(entry);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    entry->Kind = kind;
    entry->Value = value;
    if (kind == WK_NAME_LINK) {
        UNICODE_STRING *target = WkPoolAllocate(sizeof(UNICODE_STRING));
        if (!target || !copyName((PCUNICODE_STRING)value, target)) {
            WkPoolFree(target);
            WkPoolFree(entry->Name.Buffer);
            WkPoolFree(entry);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        entry->Value = target;
    }
    entry->Next = names;
    names = entry;
    return STATUS_SUCCESS;
}

BOOLEAN WkNameRemove(PCUNICODE_STRING name, UCHAR kind)
{
    WK_NAME **link;
    for (link = &names; *link; link = &(*link)->Next)
        if ((*link)->Kind == kind && sameName(&(*link)->Name, name)) {
            WK_NAME *entry = *link;
            *link = entry->Next;
            if (entry->Kind == WK_NAME_LINK) {
                WkPoolFree(((UNICODE_STRING *)entry->Value)->Buffer);
                WkPoolFree(entry->Value);
            }
            WkPoolFree(entry->Name.Buffer);
            WkPoolFree(entry);
            return TRUE;
        }
    return FALSE;
}

PDEVICE_OBJECT WkNameResolve(PCUNICODE_STRING name)
{
    int depth;
    for (depth = 0; name && depth < 8; ++depth) {
        WK_NAME *entry = findName(name);
        if (!entry) return NULL;
        if (entry->Kind == WK_NAME_DEVICE) return entry->Value;
        /* Only a link's value is a name: an event's or a directory's is an
         * object, which must not be read as one (record 0029, section 3.2). */
        if (entry->Kind != WK_NAME_LINK) return NULL;
        name = entry->Value;
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Symbolic link objects (WDM 1.20's open and query)                   */
/* ------------------------------------------------------------------ */

#ifndef STATUS_BUFFER_TOO_SMALL
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023L)
#endif

/* A link of the flat name space opened by its name: an object of its own
 * holding the target as it was at the open, so that it stays while the
 * handle does, as NT's link object does once its name is deleted. */
typedef struct {
    UNICODE_STRING Target;             /* terminated: MaximumLength is Length + 2 */
} WK_LINK_OBJECT;

static VOID removeLink(PVOID body) { WkPoolFree(((WK_LINK_OBJECT *)body)->Target.Buffer); }

static NTSTATUS NTAPI zwOpenSymbolicLinkObject(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    UNICODE_STRING name;
    UCHAR kind;
    PVOID value;
    WK_LINK_OBJECT *link;
    NTSTATUS status;
    (void)access;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    status = WkNameForObject(attributes, &name, &kind, &value);
    if (!NT_SUCCESS(status)) return status;
    if (!name.Buffer) return STATUS_OBJECT_NAME_INVALID;
    WkPoolFree(name.Buffer);
    if (!kind) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (kind != WK_NAME_LINK) return STATUS_OBJECT_TYPE_MISMATCH;
    link = WkObjectCreate(sizeof(*link), WK_OBJECT_LINK, removeLink);
    if (!link) return STATUS_INSUFFICIENT_RESOURCES;
    link->Target.Buffer = NULL;
    if (!copyName((PCUNICODE_STRING)value, &link->Target)) {
        WkObjectDereference(link);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    *handle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)link);
    if (!*handle) {
        WkObjectDereference(link);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    return STATUS_SUCCESS;
}

/* NT's rule (ReactOS 0.4.16's ob/oblink.c read for it: facts only): with
 * ReturnedLength the target's terminator is copied too and must fit, without
 * it the characters alone; ReturnedLength is the length with the terminator,
 * given whether or not the buffer was big enough. */
static NTSTATUS NTAPI zwQuerySymbolicLinkObject(HANDLE handle, PUNICODE_STRING target, PULONG returned)
{
    ULONG_PTR value;
    WK_LINK_OBJECT *link;
    USHORT used, i;
    NTSTATUS status = STATUS_SUCCESS;
    if (!WkHandleLookup(handle, WK_HANDLE_OBJECT, &value)) return STATUS_INVALID_HANDLE;
    if (!WkObjectIs((PVOID)value, WK_OBJECT_LINK)) return STATUS_OBJECT_TYPE_MISMATCH;
    if (!target) return STATUS_INVALID_PARAMETER;
    link = (WK_LINK_OBJECT *)value;
    used = returned ? link->Target.MaximumLength : link->Target.Length;
    if (used <= target->MaximumLength) {
        for (i = 0; i < used / sizeof(WCHAR); ++i) target->Buffer[i] = link->Target.Buffer[i];
        target->Length = link->Target.Length;
    } else status = STATUS_BUFFER_TOO_SMALL;
    if (returned) *returned = link->Target.MaximumLength;
    return status;
}

/* No object of these systems has security: no descriptor and nothing
 * allocated, NT's answer for an object without one (ReactOS 0.4.16's
 * ob/obsecure.c read for it: facts only). */
static NTSTATUS NTAPI obGetObjectSecurity(PVOID object, PVOID *descriptor, PBOOLEAN allocated)
{
    (void)object;
    *descriptor = NULL;
    *allocated = FALSE;
    return STATUS_SUCCESS;
}

static VOID NTAPI obReleaseObjectSecurity(PVOID descriptor, BOOLEAN allocated) { (void)descriptor; (void)allocated; }

/* ------------------------------------------------------------------ */
/* Directory objects                                                   */
/* ------------------------------------------------------------------ */

/* The name space is flat: a directory is a name of its own kind, and a
 * device's name does not need its directory. What a directory object gives a
 * driver here is its handle, the collision of names, and the name's life: as
 * long as a handle is open, or until ZwMakeTemporaryObject for a permanent
 * one. */
#define WK_NAME_DIRECTORY 4

typedef struct {
    UNICODE_STRING Name;               /* empty once the name is gone, or for none */
    ULONG Handles;
    BOOLEAN Permanent;                 /* holds a reference of its own */
} WK_DIRECTORY;

static VOID dropDirectoryName(WK_DIRECTORY *directory)
{
    if (!directory->Name.Buffer) return;
    WkNameRemove(&directory->Name, WK_NAME_DIRECTORY);
    WkPoolFree(directory->Name.Buffer);
    directory->Name.Buffer = NULL;
    directory->Name.Length = 0;
}

static VOID removeDirectory(PVOID body) { dropDirectoryName(body); }

static VOID directoryClosed(PVOID body)
{
    WK_DIRECTORY *directory = body;
    if (--directory->Handles == 0 && !directory->Permanent) dropDirectoryName(directory);
}

static NTSTATUS newDirectory(PCUNICODE_STRING name, BOOLEAN permanent, WK_DIRECTORY **result)
{
    WK_DIRECTORY *directory = WkObjectCreate(sizeof(*directory), WK_OBJECT_DIRECTORY, removeDirectory);
    NTSTATUS status;
    if (!directory) return STATUS_INSUFFICIENT_RESOURCES;
    if (name) {
        UNICODE_STRING kept;
        if (!copyName(name, &kept)) {
            WkObjectDereference(directory);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        status = WkNameInsert(name, WK_NAME_DIRECTORY, directory);
        if (!NT_SUCCESS(status)) {
            WkPoolFree(kept.Buffer);
            WkObjectDereference(directory);
            return status;
        }
        directory->Name = kept;
        if (permanent) {
            directory->Permanent = TRUE;
            WkObjectReference(directory);
        }
    }
    *result = directory;
    return STATUS_SUCCESS;
}

/* The directories NT has from boot, under which drivers put their own. */
static VOID systemDirectories(VOID)
{
    static const char *const system[] = { "\\Device", "\\??", "\\DosDevices", "\\Driver", "\\Callback", "\\BaseNamedObjects" };
    static BOOLEAN made;
    ULONG i, n;
    if (made) return;
    made = TRUE;
    for (i = 0; i < sizeof(system) / sizeof(system[0]); ++i) {
        WCHAR text[24];
        UNICODE_STRING name;
        WK_DIRECTORY *directory;
        for (n = 0; system[i][n]; ++n) text[n] = (WCHAR)system[i][n];
        name.Buffer = text;
        name.Length = name.MaximumLength = (USHORT)(n * sizeof(WCHAR));
        if (NT_SUCCESS(newDirectory(&name, TRUE, &directory))) WkObjectDereference(directory);
    }
}

/* The attributes' name as an absolute one, in pool; an empty one when they
 * give none. */
static NTSTATUS absoluteName(POBJECT_ATTRIBUTES attributes, UNICODE_STRING *full)
{
    PUNICODE_STRING name = attributes ? attributes->ObjectName : NULL;
    const UNICODE_STRING *root = NULL;
    ULONG_PTR value;
    ULONG chars, n = 0, i;
    full->Buffer = NULL;
    full->Length = full->MaximumLength = 0;
    if (!name || !name->Buffer || !name->Length) return STATUS_SUCCESS;
    if (attributes->RootDirectory) {
        if (!WkHandleLookup(attributes->RootDirectory, WK_HANDLE_OBJECT, &value)) return STATUS_INVALID_HANDLE;
        if (!WkObjectIs((PVOID)value, WK_OBJECT_DIRECTORY)) return STATUS_OBJECT_TYPE_MISMATCH;
        root = &((WK_DIRECTORY *)value)->Name;
        if (!root->Buffer || name->Buffer[0] == '\\') return STATUS_OBJECT_PATH_SYNTAX_BAD;
    } else if (name->Buffer[0] != '\\') return STATUS_OBJECT_PATH_SYNTAX_BAD;
    chars = name->Length / sizeof(WCHAR) + (root ? root->Length / sizeof(WCHAR) + 1 : 0);
    if (chars > 0x7ffe) return STATUS_NAME_TOO_LONG;
    full->Buffer = WkPoolAllocate((chars + 1) * sizeof(WCHAR));
    if (!full->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    if (root) {
        for (i = 0; i < root->Length / sizeof(WCHAR); ++i) full->Buffer[n++] = root->Buffer[i];
        full->Buffer[n++] = '\\';
    }
    for (i = 0; i < name->Length / sizeof(WCHAR); ++i) full->Buffer[n++] = name->Buffer[i];
    full->Buffer[n] = 0;
    full->Length = (USHORT)(n * sizeof(WCHAR));
    full->MaximumLength = (USHORT)(full->Length + sizeof(WCHAR));
    return STATUS_SUCCESS;
}

/* TRUE when the name's parent is the root or a directory that is there. */
static BOOLEAN parentThere(PCUNICODE_STRING name)
{
    UNICODE_STRING parent = *name;
    WK_NAME *entry;
    while (parent.Length && parent.Buffer[parent.Length / sizeof(WCHAR) - 1] != '\\') parent.Length -= sizeof(WCHAR);
    if (parent.Length <= sizeof(WCHAR)) return TRUE;
    parent.Length -= sizeof(WCHAR);
    entry = findName(&parent);
    return entry && entry->Kind == WK_NAME_DIRECTORY;
}

NTSTATUS WkNameForObject(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING full, UCHAR *kind, PVOID *value)
{
    WK_NAME *entry;
    NTSTATUS status;
    *kind = 0;
    *value = NULL;
    systemDirectories();
    status = absoluteName(attributes, full);
    if (!NT_SUCCESS(status) || !full->Buffer) return status;
    entry = findName(full);
    if (entry) {
        *kind = entry->Kind;
        *value = entry->Value;
    } else if (!parentThere(full)) {
        WkPoolFree(full->Buffer);
        full->Buffer = NULL;
        full->Length = full->MaximumLength = 0;
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI zwCreateDirectoryObject(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    ULONG flags = attributes ? attributes->Attributes : 0;
    WK_DIRECTORY *directory = NULL;
    UNICODE_STRING name;
    NTSTATUS status;
    (void)access;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    systemDirectories();
    status = absoluteName(attributes, &name);
    if (!NT_SUCCESS(status)) return status;
    if (name.Buffer) {
        WK_NAME *entry = findName(&name);
        if (entry && !(flags & OBJ_OPENIF)) status = STATUS_OBJECT_NAME_COLLISION;
        else if (entry && entry->Kind != WK_NAME_DIRECTORY) status = STATUS_OBJECT_TYPE_MISMATCH;
        else if (entry) {
            directory = entry->Value;
            WkObjectReference(directory);
            status = STATUS_OBJECT_NAME_EXISTS;
        } else if (!parentThere(&name)) status = STATUS_OBJECT_PATH_NOT_FOUND;
    }
    if (NT_SUCCESS(status) && !directory)
        status = newDirectory(name.Buffer ? &name : NULL, (BOOLEAN)((flags & OBJ_PERMANENT) != 0), &directory);
    WkPoolFree(name.Buffer);
    if (!NT_SUCCESS(status)) return status;
    *handle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)directory);
    if (*handle) {
        ++directory->Handles;
        return status;
    }
    /* Nothing but this call has seen a directory it made. */
    if (status != STATUS_OBJECT_NAME_EXISTS && directory->Permanent) {
        directory->Permanent = FALSE;
        WkObjectDereference(directory);
    }
    WkObjectDereference(directory);
    return STATUS_INSUFFICIENT_RESOURCES;
}

/* Only directories are made permanent here; any other object already has the
 * life the call asks for. */
static NTSTATUS NTAPI zwMakeTemporaryObject(HANDLE handle)
{
    ULONG_PTR value;
    if (!WkHandleLookup(handle, 0, &value)) return STATUS_INVALID_HANDLE;
    if (WkHandleLookup(handle, WK_HANDLE_OBJECT, &value) && WkObjectIs((PVOID)value, WK_OBJECT_DIRECTORY)) {
        WK_DIRECTORY *directory = (WK_DIRECTORY *)value;
        if (directory->Permanent) {
            directory->Permanent = FALSE;
            WkObjectDereference(directory);    /* the handle still holds it */
        }
    }
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Callback objects                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    LIST_ENTRY Registrations;
    BOOLEAN AllowMultiple;
    UNICODE_STRING Name;
} WK_CALLBACK;

typedef struct {
    LIST_ENTRY Entry;
    WK_CALLBACK *Callback;
    PCALLBACK_FUNCTION Function;
    PVOID Context;
} WK_REGISTRATION;

#define WK_NAME_CALLBACK 3
static int callbacksMade;

static VOID removeCallback(PVOID body)
{
    WK_CALLBACK *callback = body;
    if (callback->Name.Buffer) {
        WkNameRemove(&callback->Name, WK_NAME_CALLBACK);
        WkPoolFree(callback->Name.Buffer);
    }
}

static NTSTATUS NTAPI exCreateCallback(PCALLBACK_OBJECT *result, POBJECT_ATTRIBUTES attributes,
    BOOLEAN create, BOOLEAN allowMultiple)
{
    PUNICODE_STRING name = attributes ? attributes->ObjectName : NULL;
    WK_CALLBACK *callback;
    if (name && name->Length) {
        WK_NAME *entry = findName(name);
        if (entry && entry->Kind == WK_NAME_CALLBACK) {
            WkObjectReference(entry->Value);
            *result = entry->Value;
            return STATUS_SUCCESS;
        }
        if (entry) return STATUS_OBJECT_TYPE_MISMATCH;
    }
    if (!create) return STATUS_OBJECT_NAME_NOT_FOUND;
    callback = WkObjectCreate(sizeof(*callback), WK_OBJECT_CALLBACK, removeCallback);
    if (!callback) return STATUS_INSUFFICIENT_RESOURCES;
    callback->Registrations.Flink = callback->Registrations.Blink = &callback->Registrations;
    callback->AllowMultiple = allowMultiple;
    if (name && name->Length) {
        NTSTATUS status;
        if (!copyName(name, &callback->Name)) {
            WkObjectDereference(callback);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        status = WkNameInsert(name, WK_NAME_CALLBACK, callback);
        if (!NT_SUCCESS(status)) {
            WkPoolFree(callback->Name.Buffer);
            callback->Name.Buffer = NULL;
            WkObjectDereference(callback);
            return status;
        }
    }
    *result = (PCALLBACK_OBJECT)callback;
    return STATUS_SUCCESS;
}

static PVOID NTAPI exRegisterCallback(PCALLBACK_OBJECT object, PCALLBACK_FUNCTION function, PVOID context)
{
    WK_CALLBACK *callback = (WK_CALLBACK *)object;
    WK_REGISTRATION *registration;
    if (!WkObjectIs(callback, WK_OBJECT_CALLBACK)) return NULL;
    if (!callback->AllowMultiple && callback->Registrations.Flink != &callback->Registrations) return NULL;
    registration = WkPoolAllocate(sizeof(*registration));
    if (!registration) return NULL;
    registration->Callback = callback;
    registration->Function = function;
    registration->Context = context;
    registration->Entry.Flink = &callback->Registrations;
    registration->Entry.Blink = callback->Registrations.Blink;
    callback->Registrations.Blink->Flink = &registration->Entry;
    callback->Registrations.Blink = &registration->Entry;
    WkObjectReference(callback);
    return registration;
}

static VOID NTAPI exUnregisterCallback(PVOID handle)
{
    WK_REGISTRATION *registration = handle;
    WK_CALLBACK *callback;
    if (!registration) return;
    callback = registration->Callback;
    registration->Entry.Blink->Flink = registration->Entry.Flink;
    registration->Entry.Flink->Blink = registration->Entry.Blink;
    WkPoolFree(registration);
    WkObjectDereference(callback);
}

static VOID NTAPI exNotifyCallback(PCALLBACK_OBJECT object, PVOID argument1, PVOID argument2)
{
    WK_CALLBACK *callback = (WK_CALLBACK *)object;
    PLIST_ENTRY entry, next;
    if (!WkObjectIs(callback, WK_OBJECT_CALLBACK)) return;
    for (entry = callback->Registrations.Flink; entry != &callback->Registrations; entry = next) {
        WK_REGISTRATION *registration = (WK_REGISTRATION *)entry;
        next = entry->Flink;
        registration->Function(registration->Context, argument1, argument2);
    }
}

/* \Callback\PowerState and \Callback\SetSystemTime exist on NT from boot;
 * drivers open them without creating. Returns the power state object for
 * the Plug and Play manager's notifications. */
PCALLBACK_OBJECT WkObjectCallbacks(VOID)
{
    static PCALLBACK_OBJECT power;
    static WCHAR powerName[] = { '\\','C','a','l','l','b','a','c','k','\\','P','o','w','e','r','S','t','a','t','e',0 };
    static WCHAR timeName[] = { '\\','C','a','l','l','b','a','c','k','\\','S','e','t','S','y','s','t','e','m','T','i','m','e',0 };
    if (!callbacksMade) {
        UNICODE_STRING name;
        OBJECT_ATTRIBUTES attributes;
        PCALLBACK_OBJECT time;
        attributes.Length = sizeof(attributes);
        attributes.RootDirectory = NULL;
        attributes.ObjectName = &name;
        attributes.Attributes = 0;
        attributes.SecurityDescriptor = attributes.SecurityQualityOfService = NULL;
        name.Buffer = powerName;
        name.Length = sizeof(powerName) - sizeof(WCHAR);
        name.MaximumLength = sizeof(powerName);
        exCreateCallback(&power, &attributes, TRUE, TRUE);
        name.Buffer = timeName;
        name.Length = sizeof(timeName) - sizeof(WCHAR);
        name.MaximumLength = sizeof(timeName);
        exCreateCallback(&time, &attributes, TRUE, TRUE);
        callbacksMade = 1;
    }
    return power;
}

VOID WkObjectNotifyPowerState(PVOID argument1, PVOID argument2)
{
    exNotifyCallback(WkObjectCallbacks(), argument1, argument2);
}

/* ------------------------------------------------------------------ */
/* Debug output                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    char *Buffer;
    ULONG Used, Size;
} WK_OUT;

static VOID put(WK_OUT *out, char c)
{
    if (out->Used + 1 < out->Size) out->Buffer[out->Used++] = c;
}

/* 64-bit by 10 in 16-bit steps: no 64-bit division in the image. */
static ULONG divide10(ULONGLONG *value)
{
    ULONG parts[4], i, remainder = 0;
    ULONGLONG v = *value, q = 0;
    for (i = 0; i < 4; ++i) parts[i] = (ULONG)(v >> (48 - 16 * i)) & 0xffff;
    for (i = 0; i < 4; ++i) {
        ULONG d = (remainder << 16) | parts[i];
        q = (q << 16) | (d / 10);
        remainder = d % 10;
    }
    *value = q;
    return remainder;
}

static VOID putNumber(WK_OUT *out, ULONGLONG value, ULONG base, BOOLEAN negative, BOOLEAN upperCase,
    BOOLEAN leftAlign, char pad, ULONG width)
{
    char digits[24];
    ULONG n = 0, length;
    const char *table = upperCase ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        ULONG digit;
        if (base == 10) digit = divide10(&value);
        else { digit = (ULONG)(value & (base - 1)); value >>= base == 16 ? 4 : 3; }
        digits[n++] = table[digit];
    } while (value && n < sizeof(digits));
    length = n + (negative ? 1 : 0);
    if (negative && pad == '0') put(out, '-');
    if (!leftAlign) while (width > length) { put(out, pad); --width; }
    if (negative && pad != '0') put(out, '-');
    while (n) put(out, digits[--n]);
    if (leftAlign) while (width > length) { put(out, ' '); --width; }
}

static VOID putString(WK_OUT *out, const char *text, const WCHAR *wide, ULONG length, BOOLEAN counted,
    LONG precision, BOOLEAN leftAlign, ULONG width)
{
    ULONG i, n = 0;
    if (!text && !wide) { text = "(null)"; counted = FALSE; wide = NULL; }
    if (!counted) for (n = 0; text ? text[n] : wide[n]; ++n) ;
    else n = length;
    if (precision >= 0 && (ULONG)precision < n) n = (ULONG)precision;
    if (!leftAlign) while (width > n) { put(out, ' '); --width; }
    for (i = 0; i < n; ++i) put(out, (char)(text ? text[i] : (wide[i] < 128 ? (char)wide[i] : '?')));
    if (leftAlign) while (width > n) { put(out, ' '); --width; }
}

/* The formats drivers use with DbgPrint: flags - and 0, width, precision,
 * the size prefixes h, l, ll, I64 and w, and c, C, s, S, Z, wZ, d, i, u,
 * x, X, o, p. */
ULONG WkFormat(char *buffer, ULONG size, PCSTR format, va_list arguments)
{
    WK_OUT out;
    out.Buffer = buffer;
    out.Used = 0;
    out.Size = size;
    while (*format) {
        BOOLEAN leftAlign = FALSE, wide = FALSE, large = FALSE;
        char pad = ' ';
        ULONG width = 0;
        LONG precision = -1;
        if (*format != '%') { put(&out, *format++); continue; }
        ++format;
        for (;; ++format) {
            if (*format == '-') leftAlign = TRUE;
            else if (*format == '0') pad = '0';
            else if (*format == '+' || *format == ' ' || *format == '#') ;
            else break;
        }
        if (*format == '*') { width = (ULONG)va_arg(arguments, int); ++format; }
        else while (*format >= '0' && *format <= '9') width = width * 10 + (ULONG)(*format++ - '0');
        if (*format == '.') {
            ++format;
            precision = 0;
            if (*format == '*') { precision = va_arg(arguments, int); ++format; }
            else while (*format >= '0' && *format <= '9') precision = precision * 10 + (*format++ - '0');
        }
        for (;; ++format) {
            if (*format == 'h') ;
            else if (*format == 'l') { if (format[1] == 'l') { large = TRUE; ++format; } }
            else if (*format == 'w') wide = TRUE;
            else if (format[0] == 'I' && format[1] == '6' && format[2] == '4') { large = TRUE; format += 2; }
            else break;
        }
        switch (*format) {
        case 'c': put(&out, (char)va_arg(arguments, int)); break;
        case 'C': put(&out, (char)va_arg(arguments, int)); break;
        case 's':
            if (wide) putString(&out, NULL, va_arg(arguments, const WCHAR *), 0, FALSE, precision, leftAlign, width);
            else putString(&out, va_arg(arguments, const char *), NULL, 0, FALSE, precision, leftAlign, width);
            break;
        case 'S': putString(&out, NULL, va_arg(arguments, const WCHAR *), 0, FALSE, precision, leftAlign, width); break;
        case 'Z':
            if (wide) {
                PCUNICODE_STRING s = va_arg(arguments, PCUNICODE_STRING);
                if (s && s->Buffer) putString(&out, NULL, s->Buffer, s->Length / 2, TRUE, precision, leftAlign, width);
                else putString(&out, NULL, NULL, 0, FALSE, precision, leftAlign, width);
            } else {
                const ANSI_STRING *s = va_arg(arguments, const ANSI_STRING *);
                if (s && s->Buffer) putString(&out, s->Buffer, NULL, s->Length, TRUE, precision, leftAlign, width);
                else putString(&out, NULL, NULL, 0, FALSE, precision, leftAlign, width);
            }
            break;
        case 'd': case 'i': {
            LONGLONG v = large ? va_arg(arguments, LONGLONG) : va_arg(arguments, int);
            putNumber(&out, v < 0 ? (ULONGLONG)-v : (ULONGLONG)v, 10, (BOOLEAN)(v < 0), FALSE, leftAlign, pad, width);
            break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            ULONGLONG v = large ? va_arg(arguments, ULONGLONG) : va_arg(arguments, unsigned int);
            putNumber(&out, v, *format == 'u' ? 10 : *format == 'o' ? 8 : 16, FALSE, (BOOLEAN)(*format == 'X'), leftAlign, pad, width);
            break;
        }
        case 'p':
            putNumber(&out, (ULONG_PTR)va_arg(arguments, PVOID), 16, FALSE, TRUE, FALSE, '0', sizeof(PVOID) * 2);
            break;
        case '%': put(&out, '%'); break;
        case 0: --format; break;
        default: put(&out, '%'); put(&out, *format); break;
        }
        ++format;
    }
    if (size) buffer[out.Used] = 0;
    return out.Used;
}

static VOID emit(PCSTR format, va_list arguments)
{
    char line[256];
    WkFormat(line, sizeof(line), format, arguments);
    WkPlatDebug(line);
}

static ULONG __cdecl dbgPrint(PCSTR format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    emit(format, arguments);
    va_end(arguments);
    return 0;
}

static ULONG __cdecl dbgPrintEx(ULONG component, ULONG level, PCSTR format, ...)
{
    va_list arguments;
    (void)component; (void)level;
    va_start(arguments, format);
    emit(format, arguments);
    va_end(arguments);
    return 0;
}

/* XP interprets levels below 32 as a bit index and others as a mask.
 * The opt-in logger fixes every component mask at the error bit. */
static ULONG NTAPI xpVDbgPrintEx(ULONG component, ULONG level, PCSTR format, va_list arguments)
{
    ULONG mask = level < 32 ? 1UL << level : level;
    (void)component;
    if (mask & 1) emit(format, arguments);
    return 0;
}

PVOID WkVxdXpDebugLookup(const char *name, int (*same)(const char *, const char *))
{
    return same(name, "vDbgPrintEx") ? (PVOID)xpVDbgPrintEx : NULL;
}

static VOID NTAPI dbgBreakPoint(VOID) { WkPlatDebug("WINWDM: DbgBreakPoint\r\n"); }

static VOID NTAPI rtlAssert(PVOID assertion, PVOID file, ULONG line, PCHAR message)
{
    char text[256];
    WK_OUT out;
    out.Buffer = text; out.Used = 0; out.Size = sizeof(text);
    putString(&out, "WINWDM: assertion failed: ", NULL, 0, FALSE, -1, FALSE, 0);
    putString(&out, assertion, NULL, 0, FALSE, -1, FALSE, 0);
    putString(&out, " at ", NULL, 0, FALSE, -1, FALSE, 0);
    putString(&out, file, NULL, 0, FALSE, -1, FALSE, 0);
    put(&out, ':');
    putNumber(&out, line, 10, FALSE, FALSE, FALSE, ' ', 0);
    if (message) { put(&out, ' '); putString(&out, message, NULL, 0, FALSE, -1, FALSE, 0); }
    put(&out, '\r'); put(&out, '\n');
    text[out.Used] = 0;
    WkPlatDebug(text);
}

/* Bug check callbacks (WDM 1.20's KeRegisterBugCheckCallback and its
 * removal; NT 3.5 and later export them): a list of the drivers' records,
 * walked by KeBugCheckEx after its line, before it stops. The record is the
 * DDK's KBUGCHECK_CALLBACK_RECORD (ntddk.h of the Windows 2000 DDK: facts
 * only), in the driver's memory; its checksum, the sum of the routine, the
 * buffer, the length and the component, is checked before a call, so that a
 * record overwritten since is passed over, and a list whose links are broken
 * is left there. */
typedef VOID (NTAPI *WK_BUGCHECK_ROUTINE)(PVOID buffer, ULONG length);
typedef struct {
    LIST_ENTRY Entry;
    WK_BUGCHECK_ROUTINE CallbackRoutine;
    PVOID Buffer;
    ULONG Length;
    PUCHAR Component;
    ULONG_PTR Checksum;
    UCHAR State;
} WK_BUGCHECK_RECORD;
#define WK_BUFFER_EMPTY    0
#define WK_BUFFER_INSERTED 1
#define WK_BUFFER_STARTED  2
#define WK_BUFFER_FINISHED 3

static LIST_ENTRY bugCheckRecords = { &bugCheckRecords, &bugCheckRecords };

static ULONG_PTR bugCheckSum(const WK_BUGCHECK_RECORD *record)
{
    return (ULONG_PTR)record->CallbackRoutine + (ULONG_PTR)record->Buffer + (ULONG_PTR)record->Length +
           (ULONG_PTR)record->Component;
}

static BOOLEAN NTAPI keRegisterBugCheckCallback(WK_BUGCHECK_RECORD *record, WK_BUGCHECK_ROUTINE routine,
    PVOID buffer, ULONG length, PUCHAR component)
{
    ULONG token = WkPlatDisable();
    BOOLEAN done = FALSE;
    /* KeInitializeCallbackRecord leaves it empty; one inserted already is not
     * inserted twice. */
    if (record->State == WK_BUFFER_EMPTY) {
        record->CallbackRoutine = routine;
        record->Buffer = buffer;
        record->Length = length;
        record->Component = component;
        record->Checksum = bugCheckSum(record);
        record->State = WK_BUFFER_INSERTED;
        record->Entry.Flink = &bugCheckRecords;
        record->Entry.Blink = bugCheckRecords.Blink;
        bugCheckRecords.Blink->Flink = &record->Entry;
        bugCheckRecords.Blink = &record->Entry;
        done = TRUE;
    }
    WkPlatRestore(token);
    return done;
}

static BOOLEAN NTAPI keDeregisterBugCheckCallback(WK_BUGCHECK_RECORD *record)
{
    ULONG token = WkPlatDisable();
    BOOLEAN done = FALSE;
    if (record->State == WK_BUFFER_INSERTED) {
        record->Entry.Blink->Flink = record->Entry.Flink;
        record->Entry.Flink->Blink = record->Entry.Blink;
        record->State = WK_BUFFER_EMPTY;
        done = TRUE;
    }
    WkPlatRestore(token);
    return done;
}

/* With interrupts masked, as HIGH_LEVEL is on NT. A routine that faults is
 * not caught here: its record stays started, and the machine stops in it. */
static VOID bugCheckCallbacks(VOID)
{
    PLIST_ENTRY at = bugCheckRecords.Flink, last = &bugCheckRecords;
    while (at != &bugCheckRecords) {
        WK_BUGCHECK_RECORD *record = (WK_BUGCHECK_RECORD *)at;    /* Entry is first */
        if (record->Entry.Blink != last) return;
        if (record->State == WK_BUFFER_INSERTED && record->Checksum == bugCheckSum(record)) {
            record->State = WK_BUFFER_STARTED;
            record->CallbackRoutine(record->Buffer, record->Length);
            record->State = WK_BUFFER_FINISHED;
        }
        last = at;
        at = at->Flink;
    }
}

/* NT stops here; so does the VxD, with the code on the debug port, after the
 * drivers' bug check callbacks. */
static VOID NTAPI keBugCheckEx(ULONG code, ULONG_PTR p1, ULONG_PTR p2, ULONG_PTR p3, ULONG_PTR p4)
{
    char line[96];
    WK_OUT out;
    out.Buffer = line; out.Used = 0; out.Size = sizeof(line);
    putString(&out, "WINWDM: KeBugCheckEx ", NULL, 0, FALSE, -1, FALSE, 0);
    putNumber(&out, code, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, ' '); putNumber(&out, p1, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, ' '); putNumber(&out, p2, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, ' '); putNumber(&out, p3, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, ' '); putNumber(&out, p4, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, '\r'); put(&out, '\n');
    line[out.Used] = 0;
    WkPlatDebug(line);
    {
        ULONG token = WkPlatDisable();
        bugCheckCallbacks();
#ifndef WK_HOST_TEST
        for (;;) ;
#endif
        WkPlatRestore(token);
    }
}

static VOID NTAPI keBugCheck(ULONG code) { keBugCheckEx(code, 0, 0, 0, 0); }

const CCHAR WkVxdNumberProcessors = 1;
/* The one processor's bit. */
static ULONG_PTR NTAPI keQueryActiveProcessors(VOID) { return 1; }

/* A hard error a driver would have shown the user: no message box is put
 * up from here and nothing waits for one. The status and the text go to
 * the debug port, and the answer is FALSE, NT's for a hard error that was
 * not queued for display. */
static BOOLEAN NTAPI ioRaiseInformationalHardError(NTSTATUS status, PUNICODE_STRING text, PVOID thread)
{
    char line[160];
    WK_OUT out;
    (void)thread;
    out.Buffer = line; out.Used = 0; out.Size = sizeof(line);
    putString(&out, "WINWDM: hard error ", NULL, 0, FALSE, -1, FALSE, 0);
    putNumber(&out, (ULONG)status, 16, FALSE, TRUE, FALSE, '0', 8);
    if (text && text->Buffer && text->Length) {
        put(&out, ' ');
        putString(&out, NULL, text->Buffer, text->Length / sizeof(WCHAR), TRUE, 120, FALSE, 0);
    }
    put(&out, '\r'); put(&out, '\n');
    line[out.Used] = 0;
    WkPlatDebug(line);
    return FALSE;
}

const WK_EXPORT WkObjectExports[] = {
    { "ObfReferenceObject", (PVOID)obfReferenceObject },
    { "ObfDereferenceObject", (PVOID)obfDereferenceObject },
    { "ObDereferenceObject", (PVOID)obDereferenceObject },
    { "ObReferenceObjectByPointer", (PVOID)obReferenceObjectByPointer },
    { "ObReferenceObjectByHandle", (PVOID)obReferenceObjectByHandle },
    { "ZwClose", (PVOID)zwClose },
    { "ZwCreateDirectoryObject", (PVOID)zwCreateDirectoryObject },
    { "ZwMakeTemporaryObject", (PVOID)zwMakeTemporaryObject },
    { "ZwOpenSymbolicLinkObject", (PVOID)zwOpenSymbolicLinkObject },
    { "ZwQuerySymbolicLinkObject", (PVOID)zwQuerySymbolicLinkObject },
    { "ObGetObjectSecurity", (PVOID)obGetObjectSecurity },
    { "ObReleaseObjectSecurity", (PVOID)obReleaseObjectSecurity },
    { "NtClose", (PVOID)zwClose },
    { "ExCreateCallback", (PVOID)exCreateCallback },
    { "ExRegisterCallback", (PVOID)exRegisterCallback },
    { "ExUnregisterCallback", (PVOID)exUnregisterCallback },
    { "ExNotifyCallback", (PVOID)exNotifyCallback },
    { "DbgPrint", (PVOID)dbgPrint },
    { "DbgPrintEx", (PVOID)dbgPrintEx },
    { "DbgBreakPoint", (PVOID)dbgBreakPoint },
    { "RtlAssert", (PVOID)rtlAssert },
    { "KeBugCheckEx", (PVOID)keBugCheckEx },
    { "KeBugCheck", (PVOID)keBugCheck },
    { "KeRegisterBugCheckCallback", (PVOID)keRegisterBugCheckCallback },
    { "KeDeregisterBugCheckCallback", (PVOID)keDeregisterBugCheckCallback },
    { "KeQueryActiveProcessors", (PVOID)keQueryActiveProcessors },
    { "IoRaiseInformationalHardError", (PVOID)ioRaiseInformationalHardError },
    { NULL, NULL }
};
