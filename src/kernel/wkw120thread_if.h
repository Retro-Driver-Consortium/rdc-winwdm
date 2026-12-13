/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120_THREAD_IF_H
#define WK_W120_THREAD_IF_H

#include "wkw120thread_platform.h"

#if defined(WKW120_TEST_HOOKS) && !defined(WK_W120_THREAD_HOST)
/* The gate test only captures these arguments' types. The sidecar host
 * shim supplies their full declarations when running the wrappers. */
typedef struct _WK_TEST_THREAD_CLIENT_ID *PCLIENT_ID;
typedef struct _WK_TEST_THREAD_HANDLE_INFORMATION *POBJECT_HANDLE_INFORMATION;
typedef VOID (NTAPI *PKSTART_ROUTINE)(PVOID);
#endif

/* SYS side only. Include after the Windows 2000 DDK declarations. */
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
    /* The NTKERN Zw alias has the Ke ABI. This slot is evidence only. */
    const VOID *RawZwWait;
    PKTHREAD (NTAPI *CurrentThread)(VOID);
    VOID (NTAPI *InitializeEvent)(PRKEVENT, EVENT_TYPE, BOOLEAN);
    LONG (NTAPI *SetEvent)(PRKEVENT, KPRIORITY, BOOLEAN);
#ifdef WK_W120_THREAD_CANDIDATE
    PVOID (NTAPI *CurrentProcess)(VOID);
    KIRQL (NTAPI *CurrentIrql)(VOID);
#endif
} WKW120_THREAD_BOOT;

/* Copy the borrowed vectors on success. Validate the actual providers,
 * ABI, exit and dispatch services, and serialization before authorizing
 * insertion. Prepared wrappers must already be safe if reached. A failed
 * prepare leaves nothing reachable. Activation/readiness are resident. */
unsigned NTAPI WkW120ThreadPrepare(const WKW120_THREAD_BOOT *,
    const WKW120_THREAD_PLATFORM *);
unsigned NTAPI WkW120ThreadActivate(VOID);
unsigned NTAPI WkW120ThreadReady(VOID);
/* The subject is VMM EDI. RequestDrain owns delivery and retry. Drain
 * requires a context qualified for dispatcher calls and native releases. */
VOID NTAPI WkW120ThreadControl(unsigned long message, unsigned long subject);
BOOLEAN NTAPI WkW120ThreadDrain(VOID);
PVOID NTAPI WkW120ThreadAllocate(PVOID context, SIZE_T bytes);
VOID NTAPI WkW120ThreadFree(PVOID context, PVOID address);
unsigned NTAPI WkW120PrepareThreadGroup(const WKW120_THREAD_PLATFORM *);

NTSTATUS NTAPI WkW120Thread_PsCreateSystemThread(PHANDLE, ULONG,
    POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
#ifdef WK_W120_THREAD_ROUTE_0150
extern const WKW120_ROUTE_THREAD_TABLE_V1 WkW120RouteThreadTableV1;
unsigned NTAPI WkW120RouteThreadQueryV1(const WKW120_ROUTE_THREAD_TABLE_V1 **);
NTSTATUS NTAPI WkW120Thread_CreateOwned(ULONG_PTR owner, PHANDLE, ULONG,
    POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
ULONG_PTR NTAPI WkW120Thread_NewOwner(VOID);
/* At PASSIVE_LEVEL after vendor stop. A nonzero count returns a resident
 * notification event that stays valid through the loader's wait. */
ULONG NTAPI WkW120Thread_Stopping(ULONG_PTR owner, PKEVENT *event);
#endif
NTSTATUS NTAPI WkW120Thread_PsTerminateSystemThread(NTSTATUS);
NTSTATUS NTAPI WkW120Thread_ObReferenceObjectByHandle(HANDLE, ACCESS_MASK,
    POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION);
NTSTATUS NTAPI WkW120Thread_ObReferenceObjectByPointer(PVOID, ACCESS_MASK,
    POBJECT_TYPE, KPROCESSOR_MODE);
#ifdef MUTATE_47
VOID WkW120Thread_ObfReferenceObject(PVOID);
#else
VOID FASTCALL WkW120Thread_ObfReferenceObject(PVOID);
#endif
VOID FASTCALL WkW120Thread_ObfDereferenceObject(PVOID);
NTSTATUS NTAPI WkW120Thread_ZwClose(HANDLE);
NTSTATUS NTAPI WkW120Thread_KeWaitForSingleObject(PVOID, KWAIT_REASON,
    KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
NTSTATUS NTAPI WkW120Thread_KeWaitForMultipleObjects(ULONG, PVOID *, WAIT_TYPE,
    KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);
#ifdef MUTATE_46
NTSTATUS WkW120Thread_ZwWaitForSingleObject(HANDLE, BOOLEAN,
    PLARGE_INTEGER);
#else
NTSTATUS NTAPI WkW120Thread_ZwWaitForSingleObject(HANDLE, BOOLEAN,
    PLARGE_INTEGER);
#endif

#endif
