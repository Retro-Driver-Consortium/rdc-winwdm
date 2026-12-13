/* Kernel names the NDIS 5.1 loader stubs answer themselves beside
 * _vsnwprintf (design record 0044, sections 3.2.1 and 3.4): names an XP
 * miniport imports that 98 Second Edition, Me or 2000 do not export. The
 * stubs give them after the system's lookup, so a kernel that exports a
 * name keeps its own; on the routed path the companion generator leaves
 * them out, as it leaves _vsnwprintf out.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN51KERN_H
#define WINWDM_WKN51KERN_H

#include "../include/wdm_csq.h"

#ifdef _MSC_VER
#define WK51K_STDCALL __stdcall
#define WK51K_FASTCALL __fastcall
#else
#define WK51K_STDCALL
#define WK51K_FASTCALL
#endif

/* Windows XP DDK ntddk.h and wdm.h; the stdcall widths are those of the
 * XP kernel's exports. */
void WK51K_STDCALL Wk51ExFreePoolWithTag(void *block, unsigned long tag);
void *WK51K_FASTCALL Wk51InterlockedPopEntrySList(void *head);
void *WK51K_FASTCALL Wk51InterlockedPushEntrySList(void *head, void *entry);
void WK51K_STDCALL Wk51IoReuseIrp(void *irp, long status);
NTSTATUS WK51K_STDCALL Wk51IoCsqInitialize(PIO_CSQ, PIO_CSQ_INSERT_IRP,
    PIO_CSQ_REMOVE_IRP, PIO_CSQ_PEEK_NEXT_IRP, PIO_CSQ_ACQUIRE_LOCK,
    PIO_CSQ_RELEASE_LOCK, PIO_CSQ_COMPLETE_CANCELED_IRP);
void WK51K_STDCALL Wk51IoCsqInsertIrp(PIO_CSQ, PIRP, PIO_CSQ_IRP_CONTEXT);
PIRP WK51K_STDCALL Wk51IoCsqRemoveIrp(PIO_CSQ, PIO_CSQ_IRP_CONTEXT);
PIRP WK51K_STDCALL Wk51IoCsqRemoveNextIrp(PIO_CSQ, PVOID);
long WK51K_STDCALL Wk51QuerySystemInformation(unsigned long infoClass, void *buffer,
    unsigned long length, unsigned long *returned);
/* The routed image's local forms of record 0119, section 4.3 (question
 * 923), as WKN6R.SYS gives them (src/ndis/wkn6load9x.c): no 98-family or
 * 2000 table registers a WMI block or keeps a bug-check reason list. */
long WK51K_STDCALL Wk51WmiOpenBlock(void *guid, unsigned long access, void **object);
long WK51K_STDCALL Wk51WmiQueryAllData(void *block, unsigned long *size, void *buffer);
unsigned char WK51K_STDCALL Wk51RegisterBugCheckReason(void *record, void *routine,
    unsigned long reason, unsigned char *component);
unsigned char WK51K_STDCALL Wk51DeregisterBugCheckReason(void *record);
/* Trace ABIs from the XP DDK's WDM headers. */
#ifdef _MSC_VER
typedef unsigned __int64 WK51_TRACE_HANDLE;
#define WK51K_CDECL __cdecl
#else
typedef unsigned long long WK51_TRACE_HANDLE;
#define WK51K_CDECL
#endif
NTSTATUS WK51K_STDCALL Wk51WmiQueryTraceInformation(ULONG, PVOID, ULONG, PULONG, PVOID);
NTSTATUS WK51K_CDECL Wk51WmiTraceMessage(WK51_TRACE_HANDLE, ULONG, PVOID, USHORT, ...);
#if defined(WK51_KERN_9X) || defined(WK51_ROUTE_9X)
void WK51K_STDCALL Wk51KeLowerIrql(KIRQL);
KIRQL WK51K_STDCALL Wk51KeRaiseIrqlToDpcLevel(void);
void WK51K_STDCALL Wk51KeBugCheck(ULONG);
NTSTATUS WK51K_STDCALL Wk51ZwOpenFile(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
    PIO_STATUS_BLOCK, ULONG, ULONG);
NTSTATUS WK51K_STDCALL Wk51RtlCharToInteger(const char *, ULONG, PULONG);
#endif
/* The compiler helpers Vista's kernel exports (src/ndis/wkn6lmath.h); their
 * register conventions are not C's, so they are only addresses here. */
void WK51K_STDCALL Wk51Aulldvrm(void);
void Wk51Chkstk(void);
/* Called once from the stub's start, before any table entry can be used. */
void Wk51KernelInitialize(void);
#endif
