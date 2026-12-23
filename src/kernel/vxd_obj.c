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
#include "vxd_plat31.h"
#include "wdmfmt.h"
#include "wdmdpfilter.h"
#ifndef WK_HOST_TEST
#include "wdmkmdf.h"
#endif
#if defined(_MSC_VER) || defined(WK_XP_SECURITY_TEST)
#define WK_OWNED_SECURITY
#include "wdxpsecurity.h"
#include "wdmrtl.h"
#ifdef _MSC_VER
#include "vxd_seh.h"
#include "wkseh.h"
#include "wkseh_disp.h"
#else
int WkSehNarrowed(void);
int WkSehActive(void);
#endif
#endif

#ifndef HIGH_LEVEL
#define HIGH_LEVEL 31                  /* Windows 2000 DDK, x86 wdm.h */
#endif

#define WK_OBJECT_SIGNATURE 0x6a624f57UL   /* "WObj" */
#define WK_HANDLES 512

typedef struct WK_OBJECT_HEADER {
    ULONG Signature;
    volatile LONG References;
    UCHAR Kind;
    UCHAR DeletePending;               /* DeferredDelete is queued or running */
    VOID (*Remove)(PVOID body);
    WORK_QUEUE_ITEM DeferredDelete;
#ifdef WK_OWNED_SECURITY
    PVOID Security;
    struct WK_OBJECT_HEADER *SecuredNext;
#endif
#ifdef WK_HOST_TEST
    ULONG_PTR Pad;                     /* keeps the body 16-byte aligned on the host */
#endif
} WK_OBJECT_HEADER;

/* NTKERN 4.10 FE/SE returns a borrowed process pointer. Hosted
 * threads share a resident system process with the XP SP3 x86 symbol
 * size (260h) and UniqueProcessId offset (84h). */
static struct {
    WK_OBJECT_HEADER Header;
    struct {
        ULONG ReservedBeforeId[0x84 / sizeof(ULONG)];
        ULONG UniqueProcessId;
        ULONG ReservedAfterId[(0x260 - 0x88) / sizeof(ULONG)];
    } Body;
} currentProcess = {
    { WK_OBJECT_SIGNATURE, 1, WK_OBJECT_PROCESS, 0, NULL, { { NULL, NULL }, NULL, NULL }
#ifdef WK_OWNED_SECURITY
      , NULL, NULL
#endif
#ifdef WK_HOST_TEST
      , 0
#endif
    },
    { { 0 }, WK_SYSTEM_PROCESS_ID, { 0 } }
};

PVOID NTAPI WkGetCurrentProcess(VOID) { return &currentProcess.Body; }

typedef struct _WK_NAME {
    struct _WK_NAME *Next;
    UCHAR Kind;
    PVOID Value;
    UNICODE_STRING Name;
} WK_NAME;

typedef struct {
    UCHAR Kind;
    ULONG_PTR Value;
    ACCESS_MASK GrantedAccess;
} WK_HANDLE_ENTRY;

static WK_HANDLE_ENTRY handles[WK_HANDLES];
static WK_NAME *names;
#ifdef WK_OWNED_SECURITY
static WK_OBJECT_HEADER *securedObjects;

static PVOID replaceSecurity(WK_OBJECT_HEADER *header, PVOID replacement)
{
    ULONG token = WkPlatDisable();
    PVOID old = header->Security;
    if (!old && replacement) {
        header->SecuredNext = securedObjects;
        securedObjects = header;
    } else if (old && !replacement) {
        WK_OBJECT_HEADER **link = &securedObjects;
        while (*link != header) link = &(*link)->SecuredNext;
        *link = header->SecuredNext;
        header->SecuredNext = NULL;
    }
    header->Security = replacement;
    WkPlatRestore(token);
    return old;
}
#endif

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
    WK_OBJECT_HEADER *header;
    if (bytes > (ULONG)0xffffffffUL - sizeof(*header)) return NULL;
    header = WkPoolAllocate(sizeof(*header) + bytes);
    if (!header) return NULL;
    header->Signature = WK_OBJECT_SIGNATURE;
    header->References = 1;
    header->Kind = kind;
    header->DeletePending = 0;
    header->Remove = remove;
#ifdef WK_OWNED_SECURITY
    header->Security = NULL;
    header->SecuredNext = NULL;
#endif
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

static VOID finishObjectDelete(PVOID body);
static VOID NTAPI deferredObjectDelete(PVOID body);

static LONG dereference(PVOID body, BOOLEAN defer)
{
    WK_OBJECT_HEADER *header = headerOf(body);
    ULONG token;
    LONG left;
    BOOLEAN pending;
    if (!header) return 1;
    token = WkPlatDisable();
    /* The resident system process keeps its own reference. */
    if (header == &currentProcess.Header && header->References == 1) {
        WkPlatRestore(token);
        return 1;
    }
    left = --header->References;
    /* While a deferred delete is queued or running, it owns the deletion:
     * a reference taken and dropped meanwhile never deletes the object a
     * second time. The final drop arms the work item under the same lock. */
    pending = header->DeletePending;
    if (!left && !pending && defer) {
        header->DeletePending = 1;
        header->DeferredDelete.WorkerRoutine = deferredObjectDelete;
        header->DeferredDelete.Parameter = body;
    }
    WkPlatRestore(token);
    if (left || pending) return left;
    if (defer) {
        /* The embedded work item remains live until the worker finishes. */
        WvExQueueWorkItem(&header->DeferredDelete, DelayedWorkQueue);
        return 0;
    }
    finishObjectDelete(body);
    return 0;
}

static VOID NTAPI deferredObjectDelete(PVOID body)
{
    WK_OBJECT_HEADER *header = headerOf(body);
    ULONG token;
    LONG left;
    if (!header) return;
    token = WkPlatDisable();
    left = header->References;
    if (left) header->DeletePending = 0;   /* referenced again: its next final drop deletes it */
    WkPlatRestore(token);
    if (!left) finishObjectDelete(body);
}

static VOID finishObjectDelete(PVOID body)
{
    WK_OBJECT_HEADER *header = headerOf(body);
    ULONG token;
    LONG left;
    if (!header) return;
    if (header->Remove) header->Remove(body);
    /* A removal routine that took a reference keeps the object, for work it
     * cannot do where the last reference went (vxd_file.c's teardown of a
     * hosted device's file); the next last dereference calls it again. */
    token = WkPlatDisable();
    left = header->References;
    if (left) header->DeletePending = 0;
    WkPlatRestore(token);
    if (left) return;                /* kept by its removal routine */
#ifdef WK_OWNED_SECURITY
    WkXpReleaseSecurity(replaceSecurity(header, NULL), FALSE, WkPoolFree);
#endif
    header->Signature = 0;
    WkPoolFree(header);
}

VOID WkObjectDereference(PVOID body) { (void)dereference(body, FALSE); }

static LONG_PTR FASTCALL obfReferenceObject(PVOID object)
{
    WK_OBJECT_HEADER *header = headerOf(object);
    WkObjectReference(object);
    return header ? header->References : 1;
}

static LONG_PTR FASTCALL obfDereferenceObject(PVOID object)
{
    return dereference(object, FALSE);
}

VOID NTAPI WkVxdDereferenceObjectDeferDelete(PVOID object) { (void)dereference(object, TRUE); }

static VOID NTAPI obDereferenceObject(PVOID object) { WkObjectDereference(object); }

static NTSTATUS NTAPI obReferenceObjectByPointer(PVOID object, ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    (void)access; (void)type; (void)mode;
    if (!headerOf(object)) return STATUS_OBJECT_TYPE_MISMATCH;
    WkObjectReference(object);
    return STATUS_SUCCESS;
}

/* Opaque type identities for the exported object types. */
static UCHAR typeBodies[WK_OBJECT_IO_EVENT + 2];
static POBJECT_TYPE eventType = (POBJECT_TYPE)&typeBodies[WK_OBJECT_EVENT];
static POBJECT_TYPE fileType = (POBJECT_TYPE)&typeBodies[WK_OBJECT_FILE];
/* The hosted semaphore API has no semaphore handles. */
static POBJECT_TYPE semaphoreType = (POBJECT_TYPE)&typeBodies[WK_OBJECT_IO_EVENT + 1];

static NTSTATUS referenceHandle(HANDLE handle, UCHAR kind, ACCESS_MASK access,
    POBJECT_TYPE type, PVOID *object, PULONG granted);

static NTSTATUS NTAPI obReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, POBJECT_HANDLE_INFORMATION information)
{
    ULONG granted;
    NTSTATUS status;
#ifdef WK_XP_PRIVATE_TIMERS
    if (WkVxdIsPrivateTimerHandle(handle))
        return WkVxdReferencePrivateTimer(handle, access, type, mode, object, information);
#endif
    /* A gateway caller's Win32 handles are outside WINWDM's handle table
     * (record 0029, section 3.14): refused before any lookup. */
    if (mode != KernelMode) return STATUS_INVALID_HANDLE;
    status = referenceHandle(handle, 0, 0, type, object, &granted);
    (void)access;
    if (NT_SUCCESS(status) && information) {
        information->HandleAttributes = 0;
        information->GrantedAccess = granted;
    }
    return status;
}

/* ------------------------------------------------------------------ */
/* Handles                                                             */
/* ------------------------------------------------------------------ */

HANDLE WkHandleCreateAccess(UCHAR kind, ULONG_PTR value, ACCESS_MASK access)
{
    ULONG i, token = WkPlatDisable();
    for (i = 0; i < WK_HANDLES; ++i)
        if (!handles[i].Kind) {
            handles[i].Kind = kind;
            handles[i].Value = value;
            handles[i].GrantedAccess = access;
            WkPlatRestore(token);
            return (HANDLE)(ULONG_PTR)((i + 1) * 4);
        }
    WkPlatRestore(token);
    WkPlatDebug("WINWDM: handle table full\r\n");
    return NULL;
}

HANDLE WkHandleCreate(UCHAR kind, ULONG_PTR value)
{
    return WkHandleCreateAccess(kind, value, (ACCESS_MASK)~0UL);
}

static WK_HANDLE_ENTRY *entryOf(HANDLE handle)
{
    ULONG_PTR value = (ULONG_PTR)handle;
    if (!value || value & 3 || value / 4 > WK_HANDLES) return NULL;
    return &handles[value / 4 - 1];
}

/* A slot taken before its object is ready (design record 0186, section 4.1):
 * no lookup, reference or ZwClose sees it until WkHandlePublish fills it,
 * and WkHandleCancel gives it back. */
HANDLE WkHandleReserve(VOID)
{
    return WkHandleCreateAccess(WK_HANDLE_RESERVED, 0, 0);
}

VOID WkHandlePublish(HANDLE handle, UCHAR kind, ULONG_PTR value, ACCESS_MASK access)
{
    WK_HANDLE_ENTRY *entry = entryOf(handle);
    ULONG token = WkPlatDisable();
    if (entry && entry->Kind == WK_HANDLE_RESERVED) {
        entry->Value = value;
        entry->GrantedAccess = access;
        entry->Kind = kind;
    }
    WkPlatRestore(token);
}

VOID WkHandleCancel(HANDLE handle)
{
    WK_HANDLE_ENTRY *entry = entryOf(handle);
    ULONG token = WkPlatDisable();
    if (entry && entry->Kind == WK_HANDLE_RESERVED) {
        entry->Kind = 0;
        entry->Value = 0;
        entry->GrantedAccess = 0;
    }
    WkPlatRestore(token);
}

/* The handle owns a reference until close removes the entry. Take our
 * reference before restoring interrupts so close cannot take the last one. */
static NTSTATUS referenceHandle(HANDLE handle, UCHAR kind, ACCESS_MASK access,
    POBJECT_TYPE type, PVOID *object, PULONG granted)
{
    WK_HANDLE_ENTRY *entry = entryOf(handle);
    ULONG token = WkPlatDisable();
    NTSTATUS status = STATUS_INVALID_HANDLE;
    if (entry && (entry->Kind == WK_HANDLE_OBJECT || entry->Kind == WK_HANDLE_KEY) &&
        (!kind || entry->Kind == kind)) {
        WK_OBJECT_HEADER *header = headerOf((PVOID)entry->Value);
        if (header) {
            UCHAR typeKind = header->Kind == WK_OBJECT_IO_EVENT ? WK_OBJECT_EVENT : header->Kind;
            if (type && (typeKind > WK_OBJECT_IO_EVENT || type != (POBJECT_TYPE)&typeBodies[typeKind]))
                status = STATUS_OBJECT_TYPE_MISMATCH;
            else if (access & ~entry->GrantedAccess) status = STATUS_ACCESS_DENIED;
            else {
                ++header->References;
                *object = (PVOID)entry->Value;
                if (granted) *granted = entry->GrantedAccess;
                status = STATUS_SUCCESS;
            }
        }
    }
    WkPlatRestore(token);
    return status;
}

NTSTATUS WkHandleReferenceObject(HANDLE handle, UCHAR kind, ACCESS_MASK access, PVOID *object, PULONG granted)
{
    return referenceHandle(handle, kind, access, NULL, object, granted);
}

BOOLEAN WkHandleLookup(HANDLE handle, UCHAR kind, ULONG_PTR *value)
{
    WK_HANDLE_ENTRY *entry = entryOf(handle);
    ULONG token = WkPlatDisable();
    BOOLEAN found = entry && entry->Kind && entry->Kind != WK_HANDLE_RESERVED && (!kind || entry->Kind == kind);
    if (found) *value = entry->Value;
    WkPlatRestore(token);
    return found;
}

BOOLEAN WkHandleRemove(HANDLE handle, UCHAR *kind, ULONG_PTR *value)
{
    WK_HANDLE_ENTRY *entry = entryOf(handle);
    ULONG token;
    if (!entry) return FALSE;
    token = WkPlatDisable();
    if (!entry->Kind || entry->Kind == WK_HANDLE_RESERVED) {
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
#ifdef WK_XP_PRIVATE_TIMERS
    if (WkVxdIsPrivateTimerHandle(handle)) return WkVxdClosePrivateTimer(handle);
#endif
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

#ifdef WK_OWNED_SECURITY
/* MSVC installs the exception frame at entry. Call this only when the
 * VMM can deliver faults to the WINWDM chain, as in wdmrtl.c. */
static NTSTATUS captureObjectSecurity(const void *descriptor, PVOID *copy, unsigned int *length)
{
#ifdef _MSC_VER
    __try {
#endif
        return WkSdCaptureRelative(descriptor, copy, length);
#ifdef _MSC_VER
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return STATUS_INVALID_PARAMETER;
    }
#endif
}

static NTSTATUS logObjectSecurity(const void *descriptor, PVOID *copy)
{
    PVOID captured = NULL;
    unsigned int length = 0;
    NTSTATUS status;
    if (WkIrql != PASSIVE_LEVEL || WkPlat31VmmVersion() != 0x0400 ||
        !WkSehNarrowed() || !WkSehActive()) return (NTSTATUS)0xc00000bbL;
    status = captureObjectSecurity(descriptor, &captured, &length);
    if (NT_SUCCESS(status)) {
        if (WkRtlValidCapturedSecurity(captured, length))
            status = WkSdLog(captured, copy, 1);
        else
            status = STATUS_INVALID_PARAMETER;
    }
    if (captured) WkSdFree(captured);
    return status;
}

/* The owner holds a reference at PASSIVE_LEVEL. Replacement does not
 * revoke references returned to callers before the swap. For a new
 * object the initial descriptor is optional, as it was in v1.3. */
NTSTATUS WkObjectSetSecurity(PVOID object, const void *descriptor)
{
    WK_OBJECT_HEADER *header = headerOf(object);
    PVOID replacement = NULL;
    NTSTATUS status;
    if (!header) return STATUS_OBJECT_TYPE_MISMATCH;
    if (descriptor) {
        status = logObjectSecurity(descriptor, &replacement);
        if (!NT_SUCCESS(status)) return status;
    }
    WkXpReleaseSecurity(replaceSecurity(header, replacement), FALSE, WkPoolFree);
    return STATUS_SUCCESS;
}
#endif

/* The argument must be a valid object body. NT reads its object header
 * without probing the pointer. */
static NTSTATUS NTAPI obGetObjectSecurity(PVOID object, PVOID *descriptor, PBOOLEAN allocated)
{
    const volatile WK_OBJECT_HEADER *peek =
        (const volatile WK_OBJECT_HEADER *)((ULONG_PTR)object - sizeof(*peek));
#ifdef WK_OWNED_SECURITY
    WK_OBJECT_HEADER *header;
    ULONG token;
#endif
    /* NT reads the header before it writes either output. In particular,
     * a NULL or unmapped body faults instead of returning an empty result. */
    (void)peek->Kind;
#ifdef WK_OWNED_SECURITY
    token = WkPlatDisable();
    *descriptor = NULL;
    for (header = securedObjects; header; header = header->SecuredNext) {
        if (header + 1 == object) {
            *descriptor = WkXpBorrowSecurity(header->Security);
            break;
        }
    }
    WkPlatRestore(token);
#else
    *descriptor = NULL;
#endif
    *allocated = FALSE;
    return STATUS_SUCCESS;
}

static VOID NTAPI obReleaseObjectSecurity(PVOID descriptor, BOOLEAN allocated)
{
#ifdef WK_OWNED_SECURITY
    WkXpReleaseSecurity(descriptor, allocated, WkPoolFree);
#else
    (void)descriptor;
    (void)allocated;
#endif
}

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

static NTSTATUS newDirectory(PCUNICODE_STRING name, BOOLEAN permanent,
                             PVOID descriptor, WK_DIRECTORY **result)
{
    WK_DIRECTORY *directory = WkObjectCreate(sizeof(*directory), WK_OBJECT_DIRECTORY, removeDirectory);
    NTSTATUS status;
    if (!directory) return STATUS_INSUFFICIENT_RESOURCES;
#ifdef WK_OWNED_SECURITY
    if (descriptor) (void)WkObjectSetSecurity(directory, descriptor);
#else
    (void)descriptor;
#endif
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
        if (NT_SUCCESS(newDirectory(&name, TRUE, NULL, &directory))) WkObjectDereference(directory);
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
        status = newDirectory(name.Buffer ? &name : NULL, (BOOLEAN)((flags & OBJ_PERMANENT) != 0),
                              attributes ? attributes->SecurityDescriptor : NULL, &directory);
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
#ifdef WK_OWNED_SECURITY
    if (attributes && attributes->SecurityDescriptor)
        (void)WkObjectSetSecurity(callback, attributes->SecurityDescriptor);
#endif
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

/* One ANSI byte through BCSToUni (IFSMgr STORAGE.DOC and IFS.H): a source of
 * two bytes, the byte and a zero, with an input length of one, so that an
 * IFSMgr that fetches a trail byte after a DBCS lead byte reads the zero,
 * not the caller's stack. EDX:EAX is the flags and the output byte count:
 * any flag (loss or truncation) or a count other than one WCHAR gives '?'. */
unsigned short WkFormatWideFromBcs(unsigned char c,
    ULONGLONG (WK_CDECL *convert)(PWSTR, PCSTR, ULONG, ULONG))
{
    UCHAR source[2];
    WCHAR wide[2];
    ULONGLONG converted;
    source[0] = c;
    source[1] = 0;
    wide[0] = wide[1] = 0;
    converted = convert(wide, (PCSTR)source, 1, 0);   /* BCS_WANSI */
    if ((converted >> 32) || (ULONG)converted != sizeof(WCHAR)) return '?';
    return wide[0];
}

#ifndef WK_HOST_TEST
/* The Windows 95 DDK VMM.INC gives the DDB layout and initialization flag.
 * IFSMGR.INC and IFS.H give the slot and the C ABI for UniToBCS. Its code
 * can be pageable, so only call it at PASSIVE_LEVEL with interrupts on. */
#define WK_DDB_FLAGS 0x0a
#define WK_DDB_DEVICE_INIT_DONE 0x02
#define WK_DDB_SERVICE_TABLE 0x30
#define WK_DDB_SERVICE_COUNT 0x34
#define WK_IFS_UNI_TO_BCS 0x40
#define WK_IFS_BCS_TO_UNI 0x42
#define WK_BCS_WANSI 0

typedef unsigned (WK_CDECL *WK_UNI_TO_BCS)(unsigned char *, unsigned short *,
                                          unsigned, unsigned, unsigned);
ULONG WK_CDECL WkVmmGetDdb(PCSTR name);

unsigned WkFormatAnsiChar(unsigned short c, unsigned char bytes[2])
{
    static WK_UNI_TO_BCS uniToBcs;
    ULONG flags;
    if (WkIrql != PASSIVE_LEVEL || WkPlatKind() != WK_PLATFORM_95) return 0;
    flags = WkCcSaveDisable();
    WkCcRestore(flags);
    if (!(flags & WK_PLAT_INTERRUPT_FLAG)) return 0;
    if (!uniToBcs) {
        const UCHAR *ddb = (const UCHAR *)(ULONG_PTR)WkVmmGetDdb("IFSMGR  ");
        const WK_UNI_TO_BCS *services;
        if (!ddb || !(*(const USHORT *)(ddb + WK_DDB_FLAGS) & WK_DDB_DEVICE_INIT_DONE) ||
            *(const ULONG *)(ddb + WK_DDB_SERVICE_COUNT) <= WK_IFS_UNI_TO_BCS) return 0;
        services = *(const WK_UNI_TO_BCS * const *)(ddb + WK_DDB_SERVICE_TABLE);
        if (!services || !services[WK_IFS_UNI_TO_BCS]) return 0;
        uniToBcs = services[WK_IFS_UNI_TO_BCS];
    }
    return uniToBcs(bytes, &c, sizeof(c), 2, WK_BCS_WANSI);
}

/* XP DDK win_me/ifsmgr.inc and ifs.h, BCSToUni with BCS_WANSI, through the
 * thunk that keeps EDX's flags. */
ULONGLONG WK_CDECL WkIfsBcsToUni(PWSTR target, PCSTR source, ULONG bytes, ULONG charSet);

unsigned short WkFormatWideChar(unsigned char c)
{
    ULONG flags;
    const UCHAR *ddb;
    PVOID const *services;
    if (WkIrql != PASSIVE_LEVEL || WkPlatKind() != WK_PLATFORM_95) return '?';
    flags = WkCcSaveDisable();
    WkCcRestore(flags);
    if (!(flags & WK_PLAT_INTERRUPT_FLAG)) return '?';
    ddb = (const UCHAR *)(ULONG_PTR)WkVmmGetDdb("IFSMGR  ");
    if (!ddb || !(*(const USHORT *)(ddb + WK_DDB_FLAGS) & WK_DDB_DEVICE_INIT_DONE) ||
        *(const ULONG *)(ddb + WK_DDB_SERVICE_COUNT) <= WK_IFS_BCS_TO_UNI) return '?';
    /* The thunk dispatches through this table: it and the slot must be there. */
    services = *(PVOID const * const *)(ddb + WK_DDB_SERVICE_TABLE);
    if (!services || !services[WK_IFS_BCS_TO_UNI]) return '?';
    return WkFormatWideFromBcs(c, WkIfsBcsToUni);
}

#else
#define WkFormatAnsiChar NULL
#endif

ULONG WkFormat(char *buffer, ULONG size, PCSTR format, va_list arguments)
{
    size_t used;
    if (!size) return 0;
    used = WkDebugFormat(buffer, size - 1, WK_FMT_BUFFER | WK_FMT_XP, NULL, format, arguments, WkFormatAnsiChar);
    buffer[used] = 0;
    return (ULONG)used;
}

static volatile ULONG componentMasks[WK_DP_END];
static volatile ULONG win2000Mask = 1;

VOID WkVxdLoadDebugFilters(void *key, void (*read)(void *, const char *, volatile ULONG *))
{
    wkDpReadMasks(componentMasks, &win2000Mask, read, key);
}

static NTSTATUS NTAPI dbgQueryDebugFilterState(ULONG component, ULONG level)
{
    return wkDpQuery(componentMasks, win2000Mask, component, level);
}

static NTSTATUS NTAPI dbgSetDebugFilterState(ULONG component, ULONG level, BOOLEAN enabled)
{
    volatile ULONG *mask;
    ULONG token, bits = levelMask(level);
    if (component < WK_DP_END) mask = &componentMasks[component];
    else if (component == WK_DP_WIN2000) mask = &win2000Mask;
    else return STATUS_INVALID_PARAMETER_1;
    token = WkPlatDisable();
    if (enabled) *mask |= bits;
    else *mask &= ~bits;
    WkPlatRestore(token);
    return STATUS_SUCCESS;
}

VOID WkVxdDebugPrintV(PCSTR prefix, PCSTR format, va_list arguments)
{
    char line[WK_DEBUG_BYTES];
    size_t i, count = WkDebugFormat(line, sizeof(line), WK_FMT_DEBUG | WK_FMT_XP, prefix, format, arguments, WkFormatAnsiChar);
    ULONG token = WkPlatDisable();
    for (i = 0; i < count; ++i) {
#ifdef WK_HOST_TEST
        char byte[2];
        byte[0] = line[i];
        byte[1] = 0;
#ifdef WK_VMM_LOG_HOST_TEST
        WkPlatDebugPort(byte);
#else
        WkPlatDebug(byte);
#endif
#else
        WkCcOutByte(0xe9, (UCHAR)line[i]);
#endif
    }
    WkPlatRestore(token);
}

static ULONG NTAPI xpVDbgPrintExWithPrefix(PCSTR prefix, ULONG component, ULONG level,
                                           PCSTR format, va_list arguments)
{
    if (component != WK_DP_WIN2000 && !wkDpPrintEnabled(componentMasks, win2000Mask, component, level))
        return STATUS_SUCCESS;
    WkVxdDebugPrintV(prefix, format, arguments);
    return 1;
}

static ULONG NTAPI xpVDbgPrintEx(ULONG component, ULONG level, PCSTR format, va_list arguments)
{
    return xpVDbgPrintExWithPrefix(NULL, component, level, format, arguments);
}

static ULONG __cdecl dbgPrint(PCSTR format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    WkVxdDebugPrintV(NULL, format, arguments);
    va_end(arguments);
    return STATUS_SUCCESS;
}

static ULONG __cdecl dbgPrintEx(ULONG component, ULONG level, PCSTR format, ...)
{
    ULONG status;
    va_list arguments;
    va_start(arguments, format);
    status = xpVDbgPrintEx(component, level, format, arguments);
    va_end(arguments);
    return status;
}

PVOID WkVxdXpDebugLookup(const char *name, int (*same)(const char *, const char *))
{
    if (same(name, "vDbgPrintEx")) return (PVOID)xpVDbgPrintEx;
    if (same(name, "vDbgPrintExWithPrefix")) return (PVOID)xpVDbgPrintExWithPrefix;
    if (same(name, "DbgQueryDebugFilterState")) return (PVOID)dbgQueryDebugFilterState;
    if (same(name, "DbgSetDebugFilterState")) return (PVOID)dbgSetDebugFilterState;
    return NULL;
}

static VOID NTAPI dbgBreakPoint(VOID) { WkPlatDebug("WINWDM: DbgBreakPoint\r\n"); }

static VOID NTAPI rtlAssert(PVOID assertion, PVOID file, ULONG line, PCHAR message)
{
    char text[256];
    WK_OUT out;
    out.Buffer = text; out.Used = 0; out.Size = sizeof(text);
    putString(&out, "WINWDM: assertion failed at line ", NULL, 0, FALSE, -1, FALSE, 0);
    putNumber(&out, line, 10, FALSE, FALSE, FALSE, ' ', 0);
    put(&out, '\r'); put(&out, '\n');
    text[out.Used] = 0;
    /* The log ring stamps its records with VMM Get_System_Time, which is
     * not for interrupt time: above DISPATCH_LEVEL (a hosted ISR or a
     * synchronized routine) the line goes to the debug port only
     * (record 0178, section 4.1). */
    if (WkIrql > DISPATCH_LEVEL) WkPlatDebugPort(text);
    else WkPlatDebugPair(NULL, text);
    out.Used = 0;
    putString(&out, "WINWDM: assertion failed: ", NULL, 0, FALSE, -1, FALSE, 0);
    putString(&out, assertion, NULL, 0, FALSE, -1, FALSE, 0);
    putString(&out, " at ", NULL, 0, FALSE, -1, FALSE, 0);
    putString(&out, file, NULL, 0, FALSE, -1, FALSE, 0);
    put(&out, ':');
    putNumber(&out, line, 10, FALSE, FALSE, FALSE, ' ', 0);
    if (message) { put(&out, ' '); putString(&out, message, NULL, 0, FALSE, -1, FALSE, 0); }
    put(&out, '\r'); put(&out, '\n');
    text[out.Used] = 0;
    WkPlatDebugPort(text);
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
static VOID (*crashDmaEntry)(VOID);

VOID WkSetCrashDmaEntry(VOID (*enter)(VOID))
{
    crashDmaEntry = enter;
}

static VOID NTAPI keBugCheckEx(ULONG code, ULONG_PTR p1, ULONG_PTR p2, ULONG_PTR p3, ULONG_PTR p4)
{
    char line[96];
    WK_OUT out;
    ULONG prefix;
    out.Buffer = line; out.Used = 0; out.Size = sizeof(line);
    putString(&out, "WINWDM: KeBugCheckEx ", NULL, 0, FALSE, -1, FALSE, 0);
    putNumber(&out, code, 16, FALSE, TRUE, FALSE, '0', 8);
    prefix = out.Used;
    put(&out, '\r'); put(&out, '\n');
    line[out.Used] = 0;
    WkPlatDebugPair(NULL, line);
    out.Used = prefix;
    put(&out, ' '); putNumber(&out, p1, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, ' '); putNumber(&out, p2, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, ' '); putNumber(&out, p3, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, ' '); putNumber(&out, p4, 16, FALSE, TRUE, FALSE, '0', 8);
    put(&out, '\r'); put(&out, '\n');
    line[out.Used] = 0;
    WkPlatDebugPort(line);
    {
        ULONG token = WkPlatDisable();
#ifdef WK_HOST_TEST
        KIRQL old = WkIrql;
#endif
#ifndef WK_HOST_TEST
        WkKmdfBugCheckData[0] = code;
        WkKmdfBugCheckData[1] = p1;
        WkKmdfBugCheckData[2] = p2;
        WkKmdfBugCheckData[3] = p3;
        WkKmdfBugCheckData[4] = p4;
#endif
        if (WkPlat31IsWindows95())
            WkIrql = HIGH_LEVEL;
        if (crashDmaEntry) crashDmaEntry();
        bugCheckCallbacks();
#ifndef WK_HOST_TEST
        for (;;) ;
#else
        WkIrql = old;
#endif
        WkPlatRestore(token);
    }
}

VOID NTAPI WkVxdBugCheck(ULONG code) { keBugCheckEx(code, 0, 0, 0, 0); }
VOID NTAPI WkVxdBugCheckEx(ULONG code, ULONG_PTR p1, ULONG_PTR p2, ULONG_PTR p3, ULONG_PTR p4);
VOID NTAPI WkVxdBugCheckEx(ULONG code, ULONG_PTR p1, ULONG_PTR p2, ULONG_PTR p3, ULONG_PTR p4)
{
    keBugCheckEx(code, p1, p2, p3, p4);
}

const CCHAR WkVxdNumberProcessors = 1;
/* The one processor's bit. */
static ULONG_PTR NTAPI keQueryActiveProcessors(VOID) { return 1; }

/* A hard error a driver would have shown the user: no message box is put
 * up from here and nothing waits for one. The text goes to the port and
 * the ring records its size. FALSE means the error was not queued. */
static BOOLEAN NTAPI ioRaiseInformationalHardError(NTSTATUS status, PUNICODE_STRING text, PVOID thread)
{
    char line[160];
    WK_OUT out;
    /* XP DDK: FALSE, nothing reported, when the thread's hard errors are off. */
    if (WkSchedHardErrorsDisabled(thread)) return FALSE;
    out.Buffer = line; out.Used = 0; out.Size = sizeof(line);
    putString(&out, "WINWDM: hard error ", NULL, 0, FALSE, -1, FALSE, 0);
    putNumber(&out, (ULONG)status, 16, FALSE, TRUE, FALSE, '0', 8);
    if (text && text->Buffer && text->Length) {
        ULONG prefix = out.Used;
        putString(&out, ", text bytes ", NULL, 0, FALSE, -1, FALSE, 0);
        putNumber(&out, text->Length, 10, FALSE, FALSE, FALSE, ' ', 0);
        put(&out, '\r'); put(&out, '\n');
        line[out.Used] = 0;
        WkPlatDebugPair(NULL, line);
        out.Used = prefix;
        put(&out, ' ');
        putString(&out, NULL, text->Buffer, text->Length / sizeof(WCHAR), TRUE, 120, FALSE, 0);
        put(&out, '\r'); put(&out, '\n');
        line[out.Used] = 0;
        WkPlatDebugPort(line);
    } else {
        put(&out, '\r'); put(&out, '\n');
        line[out.Used] = 0;
        WkPlatDebug(line);
    }
    return FALSE;
}

const WK_EXPORT WkObjectExports[] = {
    { "ExEventObjectType", (PVOID)&eventType },
    { "ExSemaphoreObjectType", (PVOID)&semaphoreType },
    { "IoFileObjectType", (PVOID)&fileType },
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
    { "KeBugCheck", (PVOID)WkVxdBugCheck },
    { "KeRegisterBugCheckCallback", (PVOID)keRegisterBugCheckCallback },
    { "KeDeregisterBugCheckCallback", (PVOID)keDeregisterBugCheckCallback },
    { "KeQueryActiveProcessors", (PVOID)keQueryActiveProcessors },
    { "IoRaiseInformationalHardError", (PVOID)ioRaiseInformationalHardError },
    { NULL, NULL }
};
