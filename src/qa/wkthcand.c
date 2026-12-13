/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* Private SE/Me provider fixture (record 0137). Its ordinary event waits
 * bind to native. It passes only the supplied thread bodies to the private
 * aliases, plus deliberate refusal controls. */
#include <ntddk.h>
#include "wkcc.h"

#define NATIVE_IMPORT(name) extern PVOID _imp__##name
NATIVE_IMPORT(KeGetCurrentThread);
NATIVE_IMPORT(KeInitializeEvent);
NATIVE_IMPORT(KeQueryInterruptTime);
NATIVE_IMPORT(KeSetEvent);
NATIVE_IMPORT(KeWaitForSingleObject);
NATIVE_IMPORT(ObReferenceObjectByHandle);
NATIVE_IMPORT(ObfDereferenceObject);
#undef NATIVE_IMPORT

#define CANDIDATE_IMPORT(name) extern PVOID _imp__##name
CANDIDATE_IMPORT(WkW120ThreadReady);
CANDIDATE_IMPORT(WkW120Thread_PsCreateSystemThread);
CANDIDATE_IMPORT(WkW120Thread_PsTerminateSystemThread);
CANDIDATE_IMPORT(WkW120Thread_ObReferenceObjectByHandle);
CANDIDATE_IMPORT(WkW120Thread_ObfDereferenceObject);
CANDIDATE_IMPORT(WkW120Thread_ZwClose);
CANDIDATE_IMPORT(WkW120Thread_KeWaitForSingleObject);
CANDIDATE_IMPORT(WkW120Thread_KeWaitForMultipleObjects);
CANDIDATE_IMPORT(WkW120Thread_ZwWaitForSingleObject);
#undef CANDIDATE_IMPORT

#define CALL(name, type) ((type)_imp__##name)

typedef unsigned (NTAPI *READY)(VOID);
typedef PVOID (NTAPI *CURRENT)(VOID);
typedef ULONGLONG (NTAPI *QUERY_TIME)(VOID);
typedef VOID (NTAPI *INIT)(PKEVENT, EVENT_TYPE, BOOLEAN);
typedef LONG (NTAPI *SET)(PKEVENT, KPRIORITY, BOOLEAN);
typedef NTSTATUS (NTAPI *CREATE)(PHANDLE, ULONG, POBJECT_ATTRIBUTES,
    HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
typedef NTSTATUS (NTAPI *TERMINATE)(NTSTATUS);
typedef NTSTATUS (NTAPI *REFERENCE)(HANDLE, ACCESS_MASK, POBJECT_TYPE,
    KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION);
typedef VOID (FASTCALL *DEREFERENCE)(PVOID);
typedef NTSTATUS (NTAPI *CLOSE)(HANDLE);
typedef NTSTATUS (NTAPI *WAIT_ONE)(PVOID, KWAIT_REASON, KPROCESSOR_MODE,
    BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (NTAPI *WAIT_MANY)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON,
    KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);
typedef NTSTATUS (NTAPI *WAIT_HANDLE)(HANDLE, BOOLEAN, PLARGE_INTEGER);

typedef struct {
    KEVENT Stop;
    KEVENT Ready;
    HANDLE Handle;
    PVOID Body;
    PVOID Self;
    BOOLEAN ExplicitExit;
} WORKER;

static WORKER workers[2];
static ULONG failures;

static VOID print(const char *label, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    int shift;

    for (; *label; ++label)
        WkCcOutByte(0xe9, (UCHAR)*label);
    WkCcOutByte(0xe9, ' ');
    for (shift = 28; shift >= 0; shift -= 4)
        WkCcOutByte(0xe9, digits[(value >> shift) & 15]);
    WkCcOutByte(0xe9, '\n');
}

static BOOLEAN check(const char *label, NTSTATUS status, NTSTATUS expected)
{
    print(label, status);
    if (status == expected)
        return TRUE;
    ++failures;
    return FALSE;
}

/* The 2000 DDK ntddk.h declares the native interrupt clock as a
 * 64-bit return. Divide in 32 bits after bounding the short interval. */
static VOID elapsed(const char *label, ULONGLONG start)
{
    ULONGLONG ticks = CALL(KeQueryInterruptTime, QUERY_TIME)() - start;

    if (ticks > 0xffffffffUL)
        print("candidate invalid elapsed sample", 1);
    else
        print(label, (ULONG)ticks / 10000UL);
}

static NTSTATUS waitObject(PVOID object, LONG ms)
{
    LARGE_INTEGER time;
    ULONGLONG start;
    NTSTATUS status;

    time.QuadPart = -ms * 10000;
    start = CALL(KeQueryInterruptTime, QUERY_TIME)();
    print("WKTHCAND single wait ms", ms);
    status = CALL(WkW120Thread_KeWaitForSingleObject, WAIT_ONE)(object,
        Executive, KernelMode, FALSE, &time);
    elapsed("candidate single elapsed ms (hex)", start);
    return status;
}

static NTSTATUS waitHandle(HANDLE handle, LONG ms)
{
    LARGE_INTEGER time;
    ULONGLONG start;
    NTSTATUS status;

    time.QuadPart = -ms * 10000;
    start = CALL(KeQueryInterruptTime, QUERY_TIME)();
    print("WKTHCAND handle wait ms", ms);
    status = CALL(WkW120Thread_ZwWaitForSingleObject, WAIT_HANDLE)(handle, FALSE, &time);
    elapsed("candidate handle elapsed ms (hex)", start);
    return status;
}

static NTSTATUS waitMultiple(PVOID *objects, WAIT_TYPE type, LONG ms)
{
    LARGE_INTEGER time;
    ULONGLONG start;
    KWAIT_BLOCK blocks[2];
    NTSTATUS status;

    time.QuadPart = -ms * 10000;
    start = CALL(KeQueryInterruptTime, QUERY_TIME)();
    print("WKTHCAND multi wait ms", ms);
    status = CALL(WkW120Thread_KeWaitForMultipleObjects, WAIT_MANY)(2, objects,
        type, Executive, KernelMode, FALSE, &time, blocks);
    elapsed("candidate multi elapsed ms (hex)", start);
    return status;
}

static VOID NTAPI runWorker(PVOID context)
{
    WORKER *worker = context;
    NTSTATUS status;

    worker->Self = CALL(KeGetCurrentThread, CURRENT)();
    CALL(KeSetEvent, SET)(&worker->Ready, IO_NO_INCREMENT, FALSE);
    status = CALL(KeWaitForSingleObject, WAIT_ONE)(&worker->Stop,
        Executive, KernelMode, FALSE, NULL);
    if (worker->ExplicitExit)
        (void)CALL(WkW120Thread_PsTerminateSystemThread, TERMINATE)(status);
}

static BOOLEAN startWorker(WORKER *worker, ULONG access)
{
    LARGE_INTEGER time;
    NTSTATUS status;

    status = CALL(WkW120Thread_PsCreateSystemThread, CREATE)(&worker->Handle,
        access, NULL, NULL, NULL, runWorker, worker);
    print("candidate create", status);
    if (!NT_SUCCESS(status)) {
        ++failures;
        return FALSE;
    }
    time.QuadPart = -50000000L;
    if (!check("candidate ready", CALL(KeWaitForSingleObject, WAIT_ONE)(&worker->Ready,
            Executive, KernelMode, FALSE, &time), STATUS_SUCCESS))
        return FALSE;
    if (!check("candidate reference",
            CALL(WkW120Thread_ObReferenceObjectByHandle, REFERENCE)(worker->Handle,
                0x001f03ffUL, NULL, KernelMode, &worker->Body, NULL), STATUS_SUCCESS))
        return FALSE;
    return check("candidate identity", worker->Body == worker->Self ?
        STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
}

/* Measure NTKERN's acceptance independently of the private wrapper. */
static VOID probeReferenceMask(HANDLE handle, ACCESS_MASK access, const char *label)
{
    PVOID body;
    NTSTATUS status = CALL(ObReferenceObjectByHandle, REFERENCE)(handle,
        access, NULL, KernelMode, &body, NULL);

    print(label, status);
    if (NT_SUCCESS(status))
        CALL(ObfDereferenceObject, DEREFERENCE)(body);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    WORKER *first = &workers[0], *second = &workers[1];
    PVOID objects[2];
    unsigned i;

    (void)driver;
    (void)registry;
    print("WKTHCAND START", 1);
    if (!CALL(WkW120ThreadReady, READY)()) {
        print("candidate provider ready", 0);
        ++failures;
        print("WKTHCAND DONE failures", failures);
        return STATUS_UNSUCCESSFUL;
    }

    for (i = 0; i < 2; ++i) {
        CALL(KeInitializeEvent, INIT)(&workers[i].Stop, NotificationEvent, FALSE);
        CALL(KeInitializeEvent, INIT)(&workers[i].Ready, NotificationEvent, FALSE);
    }
    second->ExplicitExit = TRUE;
    if (startWorker(first, 0x001fffffUL) && startWorker(second, 0x001f03ffUL)) {
        probeReferenceMask(first->Handle, 0x001fffffUL,
            "candidate native reference 001fffff");
        probeReferenceMask(first->Handle, 0x001f03ffUL,
            "candidate native reference 001f03ff");

        check("candidate single running", waitObject(first->Body, 150), STATUS_TIMEOUT);
        check("candidate handle running", waitHandle(first->Handle, 150), STATUS_TIMEOUT);
        objects[0] = second->Body;
        objects[1] = first->Body;
        check("candidate multi running", waitMultiple(objects, WaitAll, 150), STATUS_TIMEOUT);
        check("candidate foreign thread", waitObject(CALL(KeGetCurrentThread, CURRENT)(), 0),
            STATUS_NOT_SUPPORTED);
        objects[1] = &first->Ready;
        check("candidate raw event refused", waitMultiple(objects, WaitAny, 0), STATUS_NOT_SUPPORTED);

        CALL(KeSetEvent, SET)(&first->Stop, IO_NO_INCREMENT, FALSE);
        check("candidate single ended", waitObject(first->Body, 5000), STATUS_SUCCESS);
        check("candidate handle ended", waitHandle(first->Handle, 0), STATUS_SUCCESS);
        objects[1] = first->Body;
        check("candidate wait any index", waitMultiple(objects, WaitAny, 150), STATUS_WAIT_0 + 1);
        CALL(KeSetEvent, SET)(&second->Stop, IO_NO_INCREMENT, FALSE);
        check("candidate wait all ended", waitMultiple(objects, WaitAll, 5000), STATUS_SUCCESS);
    }

    for (i = 0; i < 2; ++i) {
        CALL(KeSetEvent, SET)(&workers[i].Stop, IO_NO_INCREMENT, FALSE);
        if (workers[i].Handle)
            check("candidate close", CALL(WkW120Thread_ZwClose, CLOSE)(workers[i].Handle),
                STATUS_SUCCESS);
        if (workers[i].Body)
            CALL(WkW120Thread_ObfDereferenceObject, DEREFERENCE)(workers[i].Body);
    }
    print("WKTHCAND DONE failures", failures);
    /* This fixture's waits are under test. They cannot prove it is safe
     * to unload the worker code, even when every check passed. */
    return STATUS_SUCCESS;
}
