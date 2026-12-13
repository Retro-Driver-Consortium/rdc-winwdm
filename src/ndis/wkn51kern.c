/* Kernel names the NDIS 5.1 loader stubs answer themselves (wkn51kern.h;
 * design record 0044, sections 3.2.1 and 3.4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#if defined(WK51_KERN_TEST)
#include "../qa/wkn51kern_host.h"
#elif defined(WK51_TEST)
#error "the WKN51 suites stand in for wkn51kern.c; qa/wkn51kern_test.c tests it"
#else
#include <ntddk.h>
#endif
#include "wkn51kern.h"
#include "../kernel/wkcc.h"

/* STATUS_INVALID_INFO_CLASS, Windows 2000 DDK ntstatus.h. */
#define WK51K_INVALID_INFO_CLASS ((long)0xc0000003L)
/* STATUS_WMI_GUID_NOT_FOUND and STATUS_INVALID_HANDLE, the same header. */
#define WK51K_WMI_GUID_NOT_FOUND ((long)0xc0000295L)
#define WK51K_INVALID_HANDLE ((long)0xc0000008L)

/* The lock the system's S-list routines take. On 2000 x86 they exchange
 * the whole header and ignore it; NTKERN's forms take it. One lock for
 * every list the routed image owns, as the WDM supplement keeps one
 * (kernel/wkw120.c). */
static KSPIN_LOCK slistLock;

void Wk51KernelInitialize(void)
{
    KeInitializeSpinLock(&slistLock);
}

/* ExFreePoolWithTag: the tag only checks the caller's pairing on XP's
 * checked builds; the free is the pool's own. Exact. */
void WK51K_STDCALL Wk51ExFreePoolWithTag(void *block, unsigned long tag)
{
    (void)tag;
    ExFreePool(block);
}

/* InterlockedPopEntrySList and InterlockedPushEntrySList: the XP header is
 * the SLIST_HEADER the system's own ExInterlocked forms keep, so a list the
 * system made and one the driver made are the same list (record 0041,
 * section 4.1, for the supplement's same delegation). */
void *WK51K_FASTCALL Wk51InterlockedPopEntrySList(void *head)
{
    return ExInterlockedPopEntrySList((PSLIST_HEADER)head, &slistLock);
}

void *WK51K_FASTCALL Wk51InterlockedPushEntrySList(void *head, void *entry)
{
    return ExInterlockedPushEntrySList((PSLIST_HEADER)head, (PSINGLE_LIST_ENTRY)entry, &slistLock);
}

/* IoReuseIrp (XP DDK wdm.h): IoInitializeIrp over the packet's own size and
 * stack count, keeping the allocator's flags so that its owner releases it
 * as it was allocated, and the status given. As kernel/irp.c. */
void WK51K_STDCALL Wk51IoReuseIrp(void *packet, long status)
{
    PIRP irp = packet;
    UCHAR allocationFlags = irp->AllocationFlags;
    IoInitializeIrp(irp, irp->Size, irp->StackCount);
    irp->AllocationFlags = allocationFlags;
    irp->IoStatus.Status = status;
}

/* IO_CSQ has one slot for either insert callback, as in kernel/csq.c. */
typedef union {
    PIO_CSQ_INSERT_IRP basic;
    PIO_CSQ_INSERT_IRP_EX extended;
} INSERT_CALLBACK;

/* The XP DDK's wdm.h reserves DriverContext[3] for the queue or
 * the caller's IRP context. */
NTSTATUS WK51K_STDCALL Wk51IoCsqInitialize(PIO_CSQ q, PIO_CSQ_INSERT_IRP insert,
    PIO_CSQ_REMOVE_IRP remove, PIO_CSQ_PEEK_NEXT_IRP peek, PIO_CSQ_ACQUIRE_LOCK acquire,
    PIO_CSQ_RELEASE_LOCK release, PIO_CSQ_COMPLETE_CANCELED_IRP complete)
{
    if (!q || !insert || !remove || !peek || !acquire || !release || !complete)
        return STATUS_INVALID_PARAMETER;
    q->Type = IO_TYPE_CSQ;
    q->CsqInsertIrp = insert;
    q->CsqRemoveIrp = remove;
    q->CsqPeekNextIrp = peek;
    q->CsqAcquireLock = acquire;
    q->CsqReleaseLock = release;
    q->CsqCompleteCanceledIrp = complete;
    q->ReservePointer = NULL;
    return STATUS_SUCCESS;
}

/* The queue lock protects membership and the lifetime of a live context. */
static void csqDetach(PIO_CSQ q, PIRP irp)
{
    PVOID owner = irp->Tail.Overlay.DriverContext[3];
    q->CsqRemoveIrp(q, irp);
    if (owner != q)
        ((PIO_CSQ_IRP_CONTEXT)owner)->Irp = NULL;
    irp->Tail.Overlay.DriverContext[3] = NULL;
}

static VOID NTAPI csqCancel(PDEVICE_OBJECT device, PIRP irp)
{
    PVOID owner = irp->Tail.Overlay.DriverContext[3];
    PIO_CSQ q = *(PULONG)owner == IO_TYPE_CSQ_IRP_CONTEXT
             ? ((PIO_CSQ_IRP_CONTEXT)owner)->Csq : (PIO_CSQ)owner;
    KIRQL irql;
    (void)device;
    /* IoCancelIrp has claimed the IRP. Drop its lock before taking the
     * driver's queue lock or invoking any driver callback. */
    IoReleaseCancelSpinLock(irp->CancelIrql);
    q->CsqAcquireLock(q, &irql);
    csqDetach(q, irp);
    q->CsqReleaseLock(q, irql);
    q->CsqCompleteCanceledIrp(q, irp);
}

void WK51K_STDCALL Wk51IoCsqInsertIrp(PIO_CSQ q, PIRP irp,
    PIO_CSQ_IRP_CONTEXT context)
{
    KIRQL irql;
    BOOLEAN canceled;
    if (!q || !irp)
        return;
    q->CsqAcquireLock(q, &irql);
    if (context) {
        context->Type = IO_TYPE_CSQ_IRP_CONTEXT;
        context->Csq = q;
        context->Irp = NULL;
    }
    if (q->Type == IO_TYPE_CSQ_EX) {
        INSERT_CALLBACK callback;
        callback.basic = q->CsqInsertIrp;
        if (!NT_SUCCESS(callback.extended(q, irp, NULL))) {
            q->CsqReleaseLock(q, irql);
            return;
        }
    } else {
        q->CsqInsertIrp(q, irp);
    }
    if (context)
        context->Irp = irp;
    irp->Tail.Overlay.DriverContext[3] = context ? (PVOID)context : (PVOID)q;
    /* Publish before checking Cancel. The same atomic exchange as
     * IoSetCancelRoutine claims the IRP without another kernel import. */
    (void)WK_XCHG_PTR(&irp->CancelRoutine, csqCancel);
    canceled = irp->Cancel && WK_XCHG_PTR(&irp->CancelRoutine, NULL) != NULL;
    if (canceled)
        csqDetach(q, irp);
    IoMarkIrpPending(irp);
    q->CsqReleaseLock(q, irql);
    if (canceled)
        q->CsqCompleteCanceledIrp(q, irp);
}

PIRP WK51K_STDCALL Wk51IoCsqRemoveIrp(PIO_CSQ q, PIO_CSQ_IRP_CONTEXT context)
{
    KIRQL irql;
    PIRP irp;
    if (!q || !context)
        return NULL;
    q->CsqAcquireLock(q, &irql);
    irp = context->Csq == q ? context->Irp : NULL;
    if (irp && WK_XCHG_PTR(&irp->CancelRoutine, NULL))
        csqDetach(q, irp);
    else
        irp = NULL;
    q->CsqReleaseLock(q, irql);
    return irp;
}

PIRP WK51K_STDCALL Wk51IoCsqRemoveNextIrp(PIO_CSQ q, PVOID peekContext)
{
    KIRQL irql;
    PIRP irp = NULL;
    if (!q)
        return NULL;
    q->CsqAcquireLock(q, &irql);
    while ((irp = q->CsqPeekNextIrp(q, irp, peekContext)) != NULL) {
        if (WK_XCHG_PTR(&irp->CancelRoutine, NULL)) {
            csqDetach(q, irp);
            break;
        }
    }
    q->CsqReleaseLock(q, irql);
    return irp;
}

/* ZwQuerySystemInformation where the system has none (98 Second Edition and
 * Me): no class the 98 family keeps can be read through NTKERN, so every
 * class answers STATUS_INVALID_INFO_CLASS with nothing written and a
 * returned length of zero, the answer XP gives for a class it does not
 * have. For the firmware table class (76) that XP miniports probe, among
 * them Broadcom's b57xp32.sys and k57xp32.sys, it is XP's own answer: the
 * class arrived after XP. docs/using/approximate-apis.md. */
long WK51K_STDCALL Wk51QuerySystemInformation(unsigned long infoClass, void *buffer,
    unsigned long length, unsigned long *returned)
{
    (void)infoClass; (void)buffer; (void)length;
    if (returned) *returned = 0;
    return WK51K_INVALID_INFO_CLASS;
}

/* IoWMIOpenBlock and IoWMIQueryAllData: the answers Windows gives when no
 * provider has registered the block, which the kit cannot register on the
 * 98 family; 2000 binds its own (record 0119, question 923). */
long WK51K_STDCALL Wk51WmiOpenBlock(void *guid, unsigned long access, void **object)
{
    (void)guid; (void)access;
    if (object) *object = 0;
    return WK51K_WMI_GUID_NOT_FOUND;
}

long WK51K_STDCALL Wk51WmiQueryAllData(void *block, unsigned long *size, void *buffer)
{
    (void)block; (void)size; (void)buffer;
    return WK51K_INVALID_HANDLE;
}

/* KeRegisterBugCheckReasonCallback and its deregistration, which 98 SE, Me
 * and 2000 lack: no kernel of theirs keeps a reason list or calls one, so
 * the record is refused (FALSE, Windows' answer for a record it does not
 * take) and the deregistration finds nothing, as WKN6R.SYS answers. */
unsigned char WK51K_STDCALL Wk51RegisterBugCheckReason(void *record, void *routine,
    unsigned long reason, unsigned char *component)
{
    (void)record; (void)routine; (void)reason; (void)component;
    return 0;
}

unsigned char WK51K_STDCALL Wk51DeregisterBugCheckReason(void *record)
{
    (void)record;
    return 0;
}

/* The 98-family idle trace answers follow kernel/wdmsvc.c. On 2000
 * the approximate trace answers follow kernel/wkw120opt.c. */
NTSTATUS WK51K_STDCALL Wk51WmiQueryTraceInformation(ULONG information, PVOID buffer,
    ULONG bytes, PULONG needed, PVOID extra)
{
    (void)information; (void)buffer; (void)bytes; (void)extra;
#ifdef WK51_KERN_9X
    (void)needed;
    return STATUS_NOT_SUPPORTED;
#else
    if (needed) *needed = 0;
    return (NTSTATUS)0xc0000225L; /* STATUS_NOT_FOUND */
#endif
}

NTSTATUS WK51K_CDECL Wk51WmiTraceMessage(WK51_TRACE_HANDLE logger, ULONG flags,
    PVOID guid, USHORT number, ...)
{
    (void)logger; (void)flags; (void)guid; (void)number;
#ifdef WK51_KERN_9X
    return (NTSTATUS)WK51K_INVALID_HANDLE;
#else
    return STATUS_SUCCESS;
#endif
}

#ifdef WK51_KERN_9X
#include "../kernel/wkcharint.h"

/* Use NTKERN and HAL primitives as the WKW120 wrappers do. */
void WK51K_STDCALL Wk51KeLowerIrql(KIRQL level)
{
    KfLowerIrql(level);
}

KIRQL WK51K_STDCALL Wk51KeRaiseIrqlToDpcLevel(void)
{
    return KfRaiseIrql(DISPATCH_LEVEL);
}

void WK51K_STDCALL Wk51KeBugCheck(ULONG code)
{
    KeBugCheckEx(code, 0, 0, 0, 0);
}

NTSTATUS WK51K_STDCALL Wk51ZwOpenFile(PHANDLE handle, ACCESS_MASK access,
    POBJECT_ATTRIBUTES attributes, PIO_STATUS_BLOCK iosb, ULONG share, ULONG options)
{
    return ZwCreateFile(handle, access, attributes, iosb, NULL, 0, share, FILE_OPEN, options, NULL, 0);
}

NTSTATUS WK51K_STDCALL Wk51RtlCharToInteger(const char *text, ULONG base, PULONG result)
{
    unsigned int value;
    if (!text || !result || !WkParseCharInteger(text, base, &value))
        return STATUS_INVALID_PARAMETER;
    *result = value;
    return STATUS_SUCCESS;
}
#endif

#ifndef WK51_KERN_TEST
#include "wkn6lmath.h"
/* Jumps, not calls: the helpers keep their caller's stack and registers. */
__declspec(naked) void WK51K_STDCALL Wk51Aulldvrm(void) { __asm jmp localAulldvrm }
__declspec(naked) void Wk51Chkstk(void) { __asm jmp localChkstk }
#endif
