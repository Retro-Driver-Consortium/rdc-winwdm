/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120_THREAD_PLATFORM_H
#define WK_W120_THREAD_PLATFORM_H

#include <stddef.h>
#include "wkcc.h"

/* The supplement's private exports are stdcall (0041, section 7; 0042,
 * section 4.9). The form that spells stdcall on each compiler. */
#if defined(_MSC_VER)
#define WKW120_STDCALL __stdcall
#elif defined(__GNUC__) && defined(__i386__)
#define WKW120_STDCALL __attribute__((stdcall))
#else
#define WKW120_STDCALL
#endif

/* SIZE_T and ULONG_PTR in the Windows 2000 DDK basetsd.h are
 * unsigned long on x86. The host model uses uintptr_t for both. */
#if defined(_MSC_VER) && defined(_M_IX86)
typedef unsigned long WK_W120_THREAD_WORD;
#else
#include <stdint.h>
typedef uintptr_t WK_W120_THREAD_WORD;
#endif

#define WKW120_THREAD_ABI 1u
#define WK_W120_THREAD_QUALIFIED_ABI 2u
#define WK_W120_THREAD_CANDIDATE_ABI 3u
#define WKW120_THREAD_SE 1u
#define WKW120_THREAD_ME 2u
#define WKW120_PREPARE_THREAD_GROUP "WkW120PrepareThreadGroup"
#define WKW120_ACTIVATE_THREAD_GROUP "WkW120ThreadActivate"
#define WKW120_THREAD_READY "WkW120ThreadReady"
#define WKW120_THREAD_CONTROL "WkW120ThreadControl"
#define WKW120_THREAD_DRAIN "WkW120ThreadDrain"
#define WKW120_THREAD_ALLOCATE "WkW120ThreadAllocate"
#define WKW120_THREAD_FREE "WkW120ThreadFree"
#define WKW120_THREAD_COUNT 10
#define WKW120_THREAD_NAMES(X) \
    X(KeWaitForMultipleObjects) \
    X(KeWaitForSingleObject) \
    X(ObReferenceObjectByHandle) \
    X(ObReferenceObjectByPointer) \
    X(ObfDereferenceObject) \
    X(ObfReferenceObject) \
    X(PsCreateSystemThread) \
    X(PsTerminateSystemThread) \
    X(ZwClose) \
    X(ZwWaitForSingleObject)

#define WKW120_ROUTE_THREAD_QUERY "WkW120RouteThreadQueryV1"
#define WKW120_ROUTE_THREAD_STOPPING "WkW120Thread_Stopping"
typedef enum {
    WKW120_ROUTE_THREAD_UNAVAILABLE = 0, /* old bridge or missing export */
    WKW120_ROUTE_THREAD_OUT_OF_SCOPE,
    WKW120_ROUTE_THREAD_OPTION_OFF,
    WKW120_ROUTE_THREAD_NOT_READY,
    WKW120_ROUTE_THREAD_READY
} WKW120_ROUTE_THREAD_RESULT;

/* A boot-lifetime borrow. The 0137 aliases keep their DDK calling
 * conventions (Obf* are FASTCALL); CreateOwned prepends a stdcall owner. */
typedef struct {
    unsigned Size;
#define WKW120_ROUTE_THREAD_SLOT(name) void *name;
    WKW120_THREAD_NAMES(WKW120_ROUTE_THREAD_SLOT)
#undef WKW120_ROUTE_THREAD_SLOT
    void *CreateOwned;
    void *NewOwner; /* ULONG_PTR NTAPI (VOID): a boot-unique owner tag, 0 if inactive */
} WKW120_ROUTE_THREAD_TABLE_V1;
typedef unsigned (WKW120_STDCALL *WKW120_ROUTE_THREAD_QUERY_FN)(
    const WKW120_ROUTE_THREAD_TABLE_V1 **);

typedef unsigned long (WK_CDECL *WKW120_VMM_THREAD_FN)(void);
typedef struct {
    unsigned Abi;
    unsigned Profile;
    WKW120_VMM_THREAD_FN CurrentVmmThread;
} WKW120_THREAD_PLATFORM;
/* A qualified profile builder returns the ABI-2 prefix with resident
 * services, after checking live providers and loader serialization.
 * The returned handoff stays valid through Prepare. */
const WKW120_THREAD_PLATFORM *WK_CDECL WkW120QualifiedThreadPlatform(unsigned long module,
    unsigned profile, WKW120_VMM_THREAD_FN currentVmmThread);
typedef unsigned (WKW120_STDCALL *WKW120_PREPARE_THREAD_FN)(const WKW120_THREAD_PLATFORM *);
typedef void (WK_CDECL *WK_W120_THREAD_PRINT_LOG)(const char *);
#ifdef WK_W120_THREAD_CANDIDATE
#define WKW120_SET_THREAD_PRINT_LOG "WkW120SetThreadPrintLog"
typedef void (WKW120_STDCALL *WKW120_SET_THREAD_PRINT_LOG_FN)(WK_W120_THREAD_PRINT_LOG);
#endif
typedef unsigned (WKW120_STDCALL *WKW120_THREAD_STATE_FN)(void);
typedef void (WKW120_STDCALL *WKW120_THREAD_CONTROL_FN)(unsigned long message, unsigned long subject);

typedef void *(WKW120_STDCALL *WK_W120_THREAD_ALLOCATE_FN)(void *, WK_W120_THREAD_WORD);
typedef void (WKW120_STDCALL *WK_W120_THREAD_FREE_FN)(void *, void *);
typedef unsigned char (WKW120_STDCALL *WK_W120_THREAD_DRAIN_FN)(void);
typedef unsigned char (WKW120_STDCALL *WK_W120_THREAD_REQUEST_DRAIN)(void *);

typedef struct {
    void *Context;
    WK_W120_THREAD_ALLOCATE_FN Allocate;
    WK_W120_THREAD_FREE_FN Free;
    WK_W120_THREAD_WORD (WKW120_STDCALL *Lock)(void *);
    void (WKW120_STDCALL *Unlock)(void *, WK_W120_THREAD_WORD);
    /* NULL is an unproved identity and cannot match a private handle. */
    void *(WKW120_STDCALL *HandleNamespace)(void *, void *);
    unsigned char (WKW120_STDCALL *IsThread)(void *, void *);
    void *(WKW120_STDCALL *HandleWaitTarget)(void *, void *);
    WK_W120_THREAD_REQUEST_DRAIN RequestDrain;
} WK_W120_THREAD_SERVICES;

/* ABI 1 is the trace-only prefix. Services remain resident after Prepare. */
typedef struct {
    WKW120_THREAD_PLATFORM Base;
    const WK_W120_THREAD_SERVICES *Services;
} WK_W120_THREAD_QUALIFIED_PLATFORM;

#if defined(_M_IX86) || defined(__i386__)
WK_STATIC_ASSERT(sizeof(WKW120_ROUTE_THREAD_TABLE_V1) == 52);
WK_STATIC_ASSERT(sizeof(WKW120_THREAD_PLATFORM) == 12);
WK_STATIC_ASSERT(offsetof(WK_W120_THREAD_QUALIFIED_PLATFORM, Services) == 12);
WK_STATIC_ASSERT(sizeof(WK_W120_THREAD_QUALIFIED_PLATFORM) == 16);
WK_STATIC_ASSERT(offsetof(WK_W120_THREAD_SERVICES, RequestDrain) == 32);
WK_STATIC_ASSERT(sizeof(WK_W120_THREAD_SERVICES) == 36);
#endif

#endif
