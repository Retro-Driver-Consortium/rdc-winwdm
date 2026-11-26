/* Stage 2 of the VMM backend: interrupts through VPICD (design record 0004,
 * section 3.6).
 *
 * The translated vector stage 2 puts in a start IRP is the IRQ number
 * (record 0004, D7), so IoConnectInterrupt takes Vector as the IRQ. One
 * VPICD virtualization serves every hosted interrupt on an IRQ: VPICD
 * calls one handler per virtualization, and the hosted ISRs on the line are
 * called in turn from it, as NT calls the ISRs of a shared line.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "vxd_vmm.h"
#include "vxd_plat31.h"

#ifndef WK_HOST_TEST
/* VPICD 3.x reads the descriptor up to VID_IRET_Time_Out, 28 bytes (VPICD.INC of
 * the Windows 3.0 and 3.1 DDKs); the 4.0 fields come after it (record 0009,
 * section 3.2). Checked on the x86 build only, where the layout is VPICD's. */
WK_STATIC_ASSERT(FIELD_OFFSET(WK_VPICD_DESCRIPTOR, VID_IRQ_Number) == 0);
WK_STATIC_ASSERT(FIELD_OFFSET(WK_VPICD_DESCRIPTOR, VID_Options) == 2);
WK_STATIC_ASSERT(FIELD_OFFSET(WK_VPICD_DESCRIPTOR, VID_Hw_Int_Proc) == 4);
WK_STATIC_ASSERT(FIELD_OFFSET(WK_VPICD_DESCRIPTOR, VID_IRET_Time_Out) == 24);
/* The 4.0 fields after the 3.x prefix. */
WK_STATIC_ASSERT(FIELD_OFFSET(WK_VPICD_DESCRIPTOR, VID_Hw_Int_Ref) >= 28);
#endif

typedef struct _WK_IRQ WK_IRQ;

typedef struct _WK_INTERRUPT {
    struct _WK_INTERRUPT *Next;
    WK_IRQ *Line;
    PKSERVICE_ROUTINE Routine;
    PVOID Context;
    KIRQL Irql;
    KIRQL SynchronizeIrql;
    BOOLEAN Shared;
    KINTERRUPT_MODE Mode;
} WK_INTERRUPT;

struct _WK_IRQ {
    WK_IRQ *Next;
    ULONG Number;
    unsigned long Handle;
    WK_INTERRUPT *First;
    WK_VPICD_DESCRIPTOR Descriptor;
};

static WK_IRQ *lines;

static KIRQL highestIrql(WK_IRQ *line)
{
    WK_INTERRUPT *i;
    KIRQL irql = 0;
    for (i = line->First; i; i = i->Next) if (i->Irql > irql) irql = i->Irql;
    return irql;
}

/* VPICD's handler (through WkVpicdHardwareThunk), interrupts masked. */
static ULONG claimedCount;
int WK_CDECL WkIrqDispatch(unsigned long reference);

/* VPICD 3.x's handler (through WkVpicdHardwareThunk31): the line found by
 * the IRQ handle, since VPICD 3.x passes no reference data (record 0009,
 * section 3.2). A handle not on the list, as in the moment between the
 * virtualization and the line's place on it, is not ours. */
int WK_CDECL WkIrqDispatchByHandle(unsigned long handle)
{
    WK_IRQ *line;
    for (line = lines; line; line = line->Next)
        if (line->Handle == handle) return WkIrqDispatch((unsigned long)(ULONG_PTR)line);
    return 0;
}

/* The gate of design record 0038, section 3.5: closed by WkStage2Exit
 * before it gives anything up, after which no hosted routine is called and
 * nothing is claimed, so VPICD offers each interrupt to the line's next
 * owner; the scheduler's queues are left as the last pass left them. */
static volatile BOOLEAN stopped;
VOID WkIrqStop(VOID) { stopped = TRUE; }

int WK_CDECL WkIrqDispatch(unsigned long reference)
{
    WK_IRQ *line = (WK_IRQ *)reference;
    WK_INTERRUPT *i;
    KIRQL old = WkIrql;
    BOOLEAN claimed = FALSE;
    if (stopped) return 0;
    WkIrql = highestIrql(line);
    for (i = line->First; i && !claimed; i = i->Next)
        claimed = i->Routine((PKINTERRUPT)i, i->Context);
    WkIrql = old;
    if (claimed) {
        /* The first claimed interrupt of a line, and every 4096th, go to the
         * debug port: the readings' evidence that VPICD delivers them. */
        if (!(claimedCount++ & 4095)) WkPlatDebug("WINWDM: hosted interrupt claimed\r\n");
        WkVpicdPhysEoi(line->Handle);
    }
    return claimed;
}

static NTSTATUS NTAPI ioConnectInterrupt(PKINTERRUPT *result, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronizeIrql, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY processors, BOOLEAN floatingSave)
{
    WK_IRQ *line;
    WK_INTERRUPT *interrupt;
    ULONG token;
    (void)lock; (void)processors; (void)floatingSave;
    if (!result || !routine || vector > 15) return STATUS_INVALID_PARAMETER;
    interrupt = WkPoolAllocate(sizeof(*interrupt));
    if (!interrupt) return STATUS_INSUFFICIENT_RESOURCES;
    interrupt->Routine = routine;
    interrupt->Context = context;
    interrupt->Irql = irql;
    interrupt->SynchronizeIrql = synchronizeIrql > irql ? synchronizeIrql : irql;
    interrupt->Shared = share;
    interrupt->Mode = mode;
    for (line = lines; line && line->Number != vector; line = line->Next) ;
    if (line) {
        if (!share || !line->First->Shared) {
            WkPoolFree(interrupt);
            return STATUS_INVALID_PARAMETER;
        }
        /* Joined at the end, with interrupts masked against the handler. */
        token = WkPlatDisable();
        {
            WK_INTERRUPT **tail = &line->First;
            while (*tail) tail = &(*tail)->Next;
            *tail = interrupt;
        }
        interrupt->Line = line;
        WkPlatRestore(token);
        *result = (PKINTERRUPT)interrupt;
        return STATUS_SUCCESS;
    }
    line = WkPoolAllocate(sizeof(*line));
    if (!line) {
        WkPoolFree(interrupt);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    line->Number = vector;
    line->First = interrupt;
    interrupt->Line = line;
    line->Descriptor.VID_IRQ_Number = (unsigned short)vector;
    line->Descriptor.VID_IRET_Time_Out = 500;
    if (WkPlatKind() == WK_PLATFORM_3X) {
        /* VPICD 3.x's descriptor ends at VID_IRET_Time_Out and knows only
         * the options Read_Hw_IRR and Can_Share (record 0009, section 3.2). */
        line->Descriptor.VID_Options = WK_VPICD_OPT_CAN_SHARE;
        line->Descriptor.VID_Hw_Int_Proc = (unsigned long)(ULONG_PTR)WkVpicdHardwareThunk31;
    } else {
        line->Descriptor.VID_Options = WK_VPICD_OPT_CAN_SHARE | WK_VPICD_OPT_REF_DATA;
        line->Descriptor.VID_Hw_Int_Proc = (unsigned long)(ULONG_PTR)WkVpicdHardwareThunk;
        line->Descriptor.VID_Hw_Int_Ref = (unsigned long)(ULONG_PTR)line;
    }
    line->Handle = WkVpicdVirtualize(&line->Descriptor);
    if (!line->Handle) {
        WkPlatDebug("WINWDM: VPICD refused the IRQ\r\n");
        WkPoolFree(line);
        WkPoolFree(interrupt);
        return STATUS_INVALID_PARAMETER;
    }
    line->Next = lines;
    lines = line;
    WkVpicdPhysicallyUnmask(line->Handle);
    *result = (PKINTERRUPT)interrupt;
    return STATUS_SUCCESS;
}

static VOID NTAPI ioDisconnectInterrupt(PKINTERRUPT object)
{
    WK_INTERRUPT *interrupt = (WK_INTERRUPT *)object, **link;
    WK_IRQ *line, **lineLink;
    ULONG token;
    if (!interrupt) return;
    line = interrupt->Line;
    token = WkPlatDisable();
    for (link = &line->First; *link && *link != interrupt; link = &(*link)->Next) ;
    if (*link) *link = interrupt->Next;
    WkPlatRestore(token);
    WkPoolFree(interrupt);
    if (line->First) return;
    /* The last one: the IRQ goes back to its default owner. */
    WkVpicdPhysicallyMask(line->Handle);
    WkVpicdForceDefaultBehavior(line->Handle);
    for (lineLink = &lines; *lineLink && *lineLink != line; lineLink = &(*lineLink)->Next) ;
    if (*lineLink) *lineLink = line->Next;
    WkPoolFree(line);
}

static BOOLEAN NTAPI keSynchronizeExecution(PKINTERRUPT object, PKSYNCHRONIZE_ROUTINE routine, PVOID context)
{
    WK_INTERRUPT *interrupt = (WK_INTERRUPT *)object;
    ULONG token = WkPlatDisable();
    KIRQL old = WkIrql;
    BOOLEAN result;
    WkIrql = interrupt->SynchronizeIrql;
    result = routine(context);
    WkIrql = old;
    WkPlatRestore(token);
    return result;
}

/* The lock's state is the masking token, kept per interrupt: these calls
 * do not nest on one interrupt. */
static ULONG lockTokens[16];

static KIRQL NTAPI keAcquireInterruptSpinLock(PKINTERRUPT object)
{
    WK_INTERRUPT *interrupt = (WK_INTERRUPT *)object;
    ULONG token = WkPlatDisable();
    KIRQL old = WkIrql;
    lockTokens[interrupt->Line->Number & 15] = token;
    WkIrql = interrupt->SynchronizeIrql;
    return old;
}

static VOID NTAPI keReleaseInterruptSpinLock(PKINTERRUPT object, KIRQL old)
{
    WK_INTERRUPT *interrupt = (WK_INTERRUPT *)object;
    WkIrql = old;
    WkPlatRestore(lockTokens[interrupt->Line->Number & 15]);
}

/* ------------------------------------------------------------------ */
/* For drivers that ask the HAL (design record 0025, section 3.4)      */
/* ------------------------------------------------------------------ */

/* The buses of a PC whose IRQs and addresses the second stage knows. */
static BOOLEAN pcBus(INTERFACE_TYPE type)
{
    return type == Internal || type == Isa || type == Eisa || type == PCIBus;
}

/* The vector and IRQL the second stage's start IRP gives for the IRQ, so
 * that IoConnectInterrupt takes them back (record 0004, D7); 0 for a bus or
 * level it cannot translate, as NT's HAL answers one. */
static ULONG NTAPI halGetInterruptVector(INTERFACE_TYPE type, ULONG bus, ULONG level, ULONG vector,
    PKIRQL irql, PKAFFINITY affinity)
{
    (void)bus; (void)vector;
    if (irql) *irql = 0;
    if (affinity) *affinity = 0;
    if (!pcBus(type) || level > 15 || !irql || !affinity) return 0;
    *irql = WK_IRQL_OF(level);
    *affinity = 1;
    return level;
}

/* On a PC the bus and the processor see one address; AddressSpace 0 is
 * memory and 1 ports, and both are kept. */
static BOOLEAN NTAPI halTranslateBusAddress(INTERFACE_TYPE type, ULONG bus, PHYSICAL_ADDRESS address,
    PULONG space, PPHYSICAL_ADDRESS translated)
{
    (void)bus;
    if (!pcBus(type) || !space || !translated || address.HighPart || *space > 1) return FALSE;
    if (*space == 1 && address.LowPart > 0xffff) return FALSE;
    *translated = address;
    return TRUE;
}

const WK_EXPORT WkInterruptExports[] = {
    { "HalGetInterruptVector", (PVOID)halGetInterruptVector },
    { "HalTranslateBusAddress", (PVOID)halTranslateBusAddress },
    { "IoConnectInterrupt", (PVOID)ioConnectInterrupt },
    { "IoDisconnectInterrupt", (PVOID)ioDisconnectInterrupt },
    { "KeSynchronizeExecution", (PVOID)keSynchronizeExecution },
    { "KeAcquireInterruptSpinLock", (PVOID)keAcquireInterruptSpinLock },
    { "KeReleaseInterruptSpinLock", (PVOID)keReleaseInterruptSpinLock },
    { NULL, NULL }
};
