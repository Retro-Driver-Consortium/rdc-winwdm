/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120_THREAD_H
#define WK_W120_THREAD_H

#include <ntddk.h>
#include "wkw120thread_if.h"

/* Native forms are from the Windows 2000 DDK ntddk.h. In particular the
 * two Obf routines are VOID FASTCALL in that kit. A live provider would
 * have to be checked against this contract before binding the vector. */
typedef struct {
    NTSTATUS (NTAPI *Create)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE,
        PCLIENT_ID, PKSTART_ROUTINE, PVOID);
    NTSTATUS (NTAPI *Terminate)(NTSTATUS);
    NTSTATUS (NTAPI *ReferenceHandle)(HANDLE, ACCESS_MASK, POBJECT_TYPE,
        KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION);
    NTSTATUS (NTAPI *ReferencePointer)(PVOID, ACCESS_MASK, POBJECT_TYPE,
        KPROCESSOR_MODE);
    VOID (FASTCALL *Reference)(PVOID);
    VOID (FASTCALL *Dereference)(PVOID);
    NTSTATUS (NTAPI *Close)(HANDLE);
    NTSTATUS (NTAPI *Wait)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN,
        PLARGE_INTEGER);
    NTSTATUS (NTAPI *WaitMultiple)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON,
        KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);
    VOID (NTAPI *InitializeEvent)(PRKEVENT, EVENT_TYPE, BOOLEAN);
    LONG (NTAPI *SetEvent)(PRKEVENT, KPRIORITY, BOOLEAN);

    /* Allocate returns resident nonpaged storage. Lock returns the IRQ
     * state restored by Unlock. CurrentThread returns a borrowed body. */
    PVOID (NTAPI *Allocate)(PVOID, SIZE_T);
    VOID (NTAPI *Free)(PVOID, PVOID);
    ULONG_PTR (NTAPI *Lock)(PVOID);
    VOID (NTAPI *Unlock)(PVOID, ULONG_PTR);
    ULONG_PTR (NTAPI *CurrentThread)(PVOID, PVOID *body);
    PVOID (NTAPI *HandleNamespace)(PVOID, HANDLE);

    /* Optional, positive identification only. HandleWaitTarget supplies
     * the dispatcher object only after ReferenceHandle has validated
     * SYNCHRONIZE. The returned target is valid through the native ref. */
    BOOLEAN (NTAPI *IsThread)(PVOID, PVOID);
    PVOID (NTAPI *HandleWaitTarget)(PVOID, PVOID);
} WK_W120_THREAD_NATIVE;

typedef struct WK_W120_THREAD_RECORD WK_W120_THREAD_RECORD;
typedef struct WK_W120_POINTER_ACQUIRE WK_W120_POINTER_ACQUIRE;
#ifdef WK_W120_THREAD_ROUTE_0150
typedef struct WK_W120_THREAD_OWNER WK_W120_THREAD_OWNER;
#endif

#if defined(WK_W120_THREAD_CANDIDATE) || defined(WK_W120_THREAD_HOST)
#define WK_THREAD_CANDIDATE_PATHS
#endif

typedef struct {
    const WK_W120_THREAD_NATIVE *Native;
    PVOID Context;
    WK_W120_THREAD_RECORD *Records;
    WK_W120_POINTER_ACQUIRE *PointerAcquires;
    ULONGLONG Generation;
    ULONGLONG RetainedRecords;
    ULONG UnmatchedHandleAcquires;
    BOOLEAN DeferredReclaim;
    BOOLEAN OwnershipUncertain;
#ifdef WK_W120_THREAD_ROUTE_0150
    WK_W120_THREAD_OWNER *Owners;
    ULONG_PTR LastOwnerTag;
#endif
#ifdef WK_THREAD_CANDIDATE_PATHS
    BOOLEAN Candidate;
#endif
} WK_W120_THREADS;

#ifdef WK_W120_THREAD_ROUTE_0150
/* Question 1058 reserves this choice for the SE reference-mask probe. */
#ifndef WK_ROUTE0150_REF_TRANSLATE
#define WK_ROUTE0150_REF_TRANSLATE 0
#endif
#ifdef WK_W120_THREAD_HOST
ULONG_PTR WkThreadTestOwner(PVOID token);
#endif
#endif

#define WK_THREAD_NOT_EXECUTABLE 0x20
#define WK_THREAD_DESTROY 0x21

/* Registry and immutable vector storage are resident and outlive every
 * record. Initialize once, before any callbacks or calls into the registry.
 * Calls obey the Windows 2000 DDK IRQL contracts of their native forms. */
VOID WkThreadInitialize(WK_W120_THREADS *, const WK_W120_THREAD_NATIVE *, PVOID);

/* The native creation bridge may correlate its own start context before
 * first scheduling. Only use the context supplied to that native Create,
 * during that call. The returned generation travels with the subject. */
ULONGLONG NTAPI WkThreadBindStart(PVOID startContext, ULONG_PTR subject, PVOID body);

/* Control only records work; it makes no dispatcher or object calls.
 * Call Drain from qualified work context, and retry if it returns FALSE.
 * An unsuccessful scheduling attempt leaves the registry work pending. */
BOOLEAN WkThreadControl(WK_W120_THREADS *, ULONG message, ULONG_PTR subject,
    ULONGLONG generation);
BOOLEAN WkThreadDrain(WK_W120_THREADS *);

NTSTATUS WkThreadCreate(WK_W120_THREADS *, PHANDLE, ULONG, POBJECT_ATTRIBUTES,
    HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
NTSTATUS WkThreadTerminate(WK_W120_THREADS *, NTSTATUS);
NTSTATUS WkThreadClose(WK_W120_THREADS *, HANDLE);
NTSTATUS WkThreadReferenceHandle(WK_W120_THREADS *, HANDLE, ACCESS_MASK,
    POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION);
NTSTATUS WkThreadReferencePointer(WK_W120_THREADS *, PVOID, ACCESS_MASK,
    POBJECT_TYPE, KPROCESSOR_MODE);
VOID WkThreadReference(WK_W120_THREADS *, PVOID);
VOID WkThreadDereference(WK_W120_THREADS *, PVOID);

NTSTATUS WkThreadWait(WK_W120_THREADS *, PVOID, KWAIT_REASON, KPROCESSOR_MODE,
    BOOLEAN, PLARGE_INTEGER);
NTSTATUS WkThreadWaitMultiple(WK_W120_THREADS *, ULONG, PVOID *, WAIT_TYPE,
    KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);
NTSTATUS WkThreadWaitHandle(WK_W120_THREADS *, HANDLE, BOOLEAN, PLARGE_INTEGER);

#endif
