/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_VOLATILE_H
#define WH_VOLATILE_H

#include <ntddk.h>

#ifndef REG_OPTION_VOLATILE
#define REG_OPTION_VOLATILE 1
#endif
#define WH_CONVERTED_LEAF_MAX 200

#ifndef WH_UPCASE
#define WH_UPCASE whVolatileUpcase
static WCHAR whVolatileUpcase(WCHAR ch)
{
    return ch >= 'a' && ch <= 'z' ? (WCHAR)(ch - ('a' - 'A')) : ch;
}
#endif

static BOOLEAN whVolatilePrefix(PCWSTR *path, PULONG chars, PCSTR prefix)
{
    ULONG i;
    for (i = 0; prefix[i]; ++i) {
        if (i == *chars || WH_UPCASE((*path)[i]) != (WCHAR)prefix[i])
            return FALSE;
    }
    *path += i;
    *chars -= i;
    return TRUE;
}

static BOOLEAN whConvertedLeaf(PCWSTR leaf, ULONG chars)
{
    ULONG i;
    if (!chars || chars > WH_CONVERTED_LEAF_MAX) return FALSE;
    for (i = 0; i < chars; ++i)
        if (!leaf[i] || leaf[i] == '\\') return FALSE;
    return TRUE;
}

/* Opening a registry key with ObOpenObjectByPointer on NT 3.1 bug-checks
 * with STOP 0xD (MUTEX_LEVEL_NUMBER_VIOLATION). */
static __inline BOOLEAN WhConvertedSystem(ULONG ntVersion)
{
    return ntVersion == 0x0350 || ntVersion == 0x0351;
}

static BOOLEAN WhVolatileServicesLeaf(ULONG ntVersion, PCWSTR path, ULONG chars, ULONG options,
                                      PCWSTR *leaf, PULONG leafChars)
{
    if (!WhConvertedSystem(ntVersion) ||
        !(options & REG_OPTION_VOLATILE) || (options & (2 | 4)) || !path)
        /* 2: REG_OPTION_CREATE_LINK and 4: REG_OPTION_BACKUP_RESTORE go to the native create as given */
        return FALSE;
    if (chars && path[chars - 1] == '\\') --chars;
    if (!whVolatilePrefix(&path, &chars, "\\REGISTRY\\MACHINE\\SYSTEM\\CURRENTCONTROLSET\\SERVICES\\") ||
        !whConvertedLeaf(path, chars))
        return FALSE;
    if (leaf) *leaf = path;
    if (leafChars) *leafChars = chars;
    return TRUE;
}

static __inline BOOLEAN WhVolatileServicesChild(ULONG ntVersion, PCWSTR path, ULONG chars, ULONG options)
{
    return WhVolatileServicesLeaf(ntVersion, path, chars, options, NULL, NULL);
}

static BOOLEAN WhConvertedNameMatches(PCWSTR parent, ULONG parentChars, PCWSTR real, ULONG realChars,
                                      PCWSTR leaf, ULONG leafChars)
{
    ULONG i;
    if (realChars <= parentChars || realChars - parentChars - 1 != leafChars ||
        real[parentChars] != L'\\') return FALSE;
    for (i = 0; i < parentChars; ++i)
        if (WH_UPCASE(parent[i]) != WH_UPCASE(real[i])) return FALSE;
    real += parentChars + 1;
    for (i = 0; i < leafChars; ++i)
        if (WH_UPCASE(leaf[i]) != WH_UPCASE(real[i])) return FALSE;
    return TRUE;
}

typedef struct {
    BOOLEAN Raised;
    NTSTATUS Code;
} WH_CONVERT_EXCEPTION;

typedef NTSTATUS (*WH_CONVERT_RUN)(void (*routine)(void *), void *argument,
                                    WH_CONVERT_EXCEPTION *exception);

static void WhCompleteRequest(WH_CONVERT_RUN run, void (*routine)(void *), void *argument,
    WH_CONVERT_EXCEPTION *exception, NTSTATUS *status, void (*done)(void *), void *request)
{
    *status = run(routine, argument, exception);
    done(request);
}

/* The host keeps its handle in System across the caller's pointer open. */
typedef struct {
    int (*IsSystem)(void);
    WH_CONVERT_RUN Run;
    WH_CONVERT_RUN Post;
    NTSTATUS (*Probe)(void *context, HANDLE *handle);
    NTSTATUS (*Record)(void *context);
    NTSTATUS (*Create)(void *context, HANDLE *handle, ULONG *disposition);
    NTSTATUS (*SetMarker)(void *context, HANDLE handle);
    NTSTATUS (*Reference)(void *context, HANDLE handle, void **object);
    NTSTATUS (*OpenByPointer)(void *context, void *object);
    void (*Delete)(HANDLE handle);
    void (*Close)(HANDLE handle);
    void (*Forget)(void *context);
    void (*Dereference)(void *object);
} WH_CONVERT_OPS;

typedef struct {
    const WH_CONVERT_OPS *Ops;
    void *Context;
    HANDLE Handle;
    void *Object;
    NTSTATUS Status;
} WH_CONVERT_REQUEST;

static NTSTATUS WhInSystem(const WH_CONVERT_OPS *ops, void (*routine)(void *), void *argument,
                            WH_CONVERT_EXCEPTION *exception)
{
    WH_CONVERT_EXCEPTION ignored = { FALSE, STATUS_SUCCESS };

    if (!exception) exception = &ignored;
    return ops->IsSystem() ? ops->Run(routine, argument, exception) :
        ops->Post(routine, argument, exception);
}

static void whConvertedRelease(WH_CONVERT_REQUEST *request, BOOLEAN removeKey)
{
    if (removeKey) request->Ops->Delete(request->Handle);
    request->Ops->Close(request->Handle);
    if (removeKey) request->Ops->Forget(request->Context);
}

static void whConvertedCreateWork(void *argument)
{
    WH_CONVERT_REQUEST *request = (WH_CONVERT_REQUEST *)argument;
    const WH_CONVERT_OPS *ops = request->Ops;
    void *context = request->Context;
    HANDLE existing = NULL;
    ULONG disposition = 0;

    request->Status = ops->Probe(context, &existing);
    if (!NT_SUCCESS(request->Status)) return;
    if (existing) {
        ops->Close(existing);
        return;
    }
    request->Status = ops->Record(context);
    if (!NT_SUCCESS(request->Status)) return;
    request->Status = ops->Create(context, &request->Handle, &disposition);
    if (!NT_SUCCESS(request->Status)) {
        if (request->Handle) whConvertedRelease(request, (BOOLEAN)(disposition == REG_CREATED_NEW_KEY));
        if (!request->Handle || disposition != REG_CREATED_NEW_KEY) ops->Forget(context);
        return;
    }
    if (disposition != REG_CREATED_NEW_KEY) {
        whConvertedRelease(request, FALSE);
        ops->Forget(context);
        return;
    }

    request->Status = ops->SetMarker(context, request->Handle);
    if (NT_SUCCESS(request->Status))
        request->Status = ops->Reference(context, request->Handle, &request->Object);
    if (!NT_SUCCESS(request->Status)) {
        if (request->Object) ops->Dereference(request->Object);
        whConvertedRelease(request, TRUE);
    }
}

static void whConvertedFinishWork(void *argument)
{
    WH_CONVERT_REQUEST *request = (WH_CONVERT_REQUEST *)argument;
    whConvertedRelease(request, (BOOLEAN)!NT_SUCCESS(request->Status));
}

static void whConvertedOpenSystemWork(void *argument)
{
    WH_CONVERT_REQUEST *request = (WH_CONVERT_REQUEST *)argument;
    const WH_CONVERT_OPS *ops = request->Ops;

    request->Status = ops->OpenByPointer(request->Context, request->Object);
    ops->Dereference(request->Object);
    whConvertedFinishWork(request);
}

/* The create hook reports a native exception as a failure until leave runs. */
static NTSTATUS WhCreateWithSubject(NTSTATUS (*enter)(void *), void (*leave)(void *),
                                    void *subject, NTSTATUS (*create)(void *), void *argument)
{
    NTSTATUS status = enter(subject);

    if (!NT_SUCCESS(status)) return status;
    status = create(argument);
    leave(subject);
    return status;
}

static NTSTATUS WhConvertedCreate(const WH_CONVERT_OPS *ops, ULONG ntVersion,
                                   void *context, BOOLEAN systemHandle, BOOLEAN *forward,
                                   WH_CONVERT_EXCEPTION *exception)
{
    WH_CONVERT_REQUEST request;
    NTSTATUS status;

    *forward = FALSE;
    if (!WhConvertedSystem(ntVersion)) return (NTSTATUS)0xC00000BBL;   /* STATUS_NOT_SUPPORTED */
    request.Ops = ops;
    request.Context = context;
    request.Handle = NULL;
    request.Object = NULL;
    status = WhInSystem(ops, whConvertedCreateWork, &request, exception);
    if (!NT_SUCCESS(status)) return status;
    if (!NT_SUCCESS(request.Status)) return request.Status;
    if (!request.Object) {
        *forward = TRUE;
        return STATUS_SUCCESS;
    }
    if (systemHandle) {
        status = WhInSystem(ops, whConvertedOpenSystemWork, &request, exception);
        return NT_SUCCESS(status) ? request.Status : status;
    }
    request.Status = ops->OpenByPointer(context, request.Object);
    ops->Dereference(request.Object);
    /* The persistent thread that took the first request stays available. */
    status = WhInSystem(ops, whConvertedFinishWork, &request, exception);
    return NT_SUCCESS(status) ? request.Status : status;
}

/* The size includes both terminating NULs, including for an empty list. */
static BOOLEAN whConvertedList(PCWSTR list, ULONG used)
{
    ULONG start = 0, i = 0;
    if (used < 2 || list[used - 1] || list[used - 2]) return FALSE;
    if (!list[0]) return used == 2;
    while (i < used - 1) {
        if (!list[i]) {
            if (!whConvertedLeaf(list + start, i - start)) return FALSE;
            start = i + 1;
        }
        ++i;
    }
    return TRUE;
}

static ULONG whConvertedFind(PCWSTR list, PCWSTR leaf, ULONG chars)
{
    ULONG start = 0, i, len;
    while (list[start]) {
        for (len = 0; list[start + len]; ++len) {}
        if (len == chars) {
            for (i = 0; i < chars; ++i)
                if (WH_UPCASE(list[start + i]) != WH_UPCASE(leaf[i])) break;
            if (i == chars) break;
        }
        start += len + 1;
    }
    return start;
}

static BOOLEAN WhConvertedAppend(PWSTR list, ULONG capacity, PULONG used, PCWSTR leaf, ULONG chars)
{
    ULONG start, i;
    if (*used > capacity || !whConvertedList(list, *used) || !whConvertedLeaf(leaf, chars))
        return FALSE;
    start = whConvertedFind(list, leaf, chars);
    if (list[start]) return TRUE;
    if (capacity - start < chars + 2) return FALSE;
    for (i = 0; i < chars; ++i) list[start + i] = leaf[i];
    list[start + chars] = list[start + chars + 1] = 0;
    *used = start + chars + 2;
    return TRUE;
}

static BOOLEAN WhConvertedRemoveAt(PWSTR list, PULONG used, ULONG start, ULONG chars)
{
    ULONG len, next;
    if (!whConvertedList(list, *used) || start >= *used || !list[start] ||
        (start && list[start - 1])) return FALSE;
    for (len = 0; list[start + len]; ++len) {}
    if (len != chars) return FALSE;
    for (next = start + chars + 1; next < *used; ++next) list[next - chars - 1] = list[next];
    *used -= chars + 1;
    if (*used == 1) list[(*used)++] = 0;
    return TRUE;
}

static BOOLEAN WhConvertedRemove(PWSTR list, PULONG used, PCWSTR leaf, ULONG chars)
{
    if (!whConvertedList(list, *used) || !whConvertedLeaf(leaf, chars)) return FALSE;
    return WhConvertedRemoveAt(list, used, whConvertedFind(list, leaf, chars), chars);
}

#endif
