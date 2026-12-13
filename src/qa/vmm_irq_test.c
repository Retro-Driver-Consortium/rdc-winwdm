/* Host test of the stage-2 interrupts (src/kernel/vxd_irq.c; design record
 * 0004, section 3.6): VPICD and the platform stood in for, the hardware
 * interrupt entered by calling WkIrqDispatch as the thunk does.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_host.h"
#include "vxd_vmm.h"
#include "vxd_plat31.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

volatile KIRQL WkIrql;
static int masked, maskCalls;
static long blocksOut;
char WkVpicdHardwareThunk[1];
char WkVpicdHardwareThunk31[1];
static ULONG platformKind = WK_PLATFORM_95;
ULONG WkPlatKind(VOID) { return platformKind; }
static ULONG wdmLevel = WK_WDM_IMPLEMENTED;
ULONG WkPlat31WdmLevel(VOID) { return wdmLevel; }
static ULONG vmm4Version = 0x0400;
ULONG WkPlat31VmmVersion(VOID) { return platformKind == WK_PLATFORM_3X ? 0x030a : vmm4Version; }
BOOLEAN WkResPciIrq(ULONG bus, ULONG irq)
{
    return (bus == 0 && irq >= 3 && irq <= 15) || (bus == 3 && irq == 10);
}
BOOLEAN WkPciBusWindow(ULONG bus, ULONG space, ULONG address)
{
    return bus == 0 || (bus == 3 && space == 1 && address == 0x3400);
}

ULONG WkPlatDisable(VOID) { ULONG t = (ULONG)masked; masked = 1; ++maskCalls; return t; }
VOID WkPlatRestore(ULONG t) { masked = (int)t; }
VOID WkPlatDebug(PCSTR text) { (void)text; }
PVOID WkPoolAllocate(SIZE_T n) { ++blocksOut; return calloc(1, n); }
VOID WkPoolFree(PVOID p) { if (p) { --blocksOut; free(p); } }

/* VPICD stand-in: handle = IRQ + 0x100; records what was asked of it. */
static int virtualized[16], unmasked[16], maskedIrq[16], defaulted[16], eois[16], refuse;
static WK_VPICD_DESCRIPTOR lastDescriptor;
unsigned long WkVpicdVirtualize(WK_VPICD_DESCRIPTOR *d)
{
    if (refuse) return 0;
    lastDescriptor = *d;
    ++virtualized[d->VID_IRQ_Number];
    return d->VID_IRQ_Number + 0x100;
}
void WkVpicdPhysEoi(unsigned long irq) { ++eois[irq - 0x100]; }
void WkVpicdPhysicallyMask(unsigned long irq) { ++maskedIrq[irq - 0x100]; }
void WkVpicdPhysicallyUnmask(unsigned long irq) { ++unmasked[irq - 0x100]; }
void WkVpicdForceDefaultBehavior(unsigned long irq) { ++defaulted[irq - 0x100]; }

static PVOID find(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkInterruptExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: export %s missing\n", name);
    exit(1);
}

typedef NTSTATUS (*CONNECT)(PKINTERRUPT *, PKSERVICE_ROUTINE, PVOID, PKSPIN_LOCK, ULONG, KIRQL, KIRQL,
    KINTERRUPT_MODE, BOOLEAN, KAFFINITY, BOOLEAN);
typedef VOID (*DISCONNECT)(PKINTERRUPT);
typedef BOOLEAN (*SYNC)(PKINTERRUPT, PKSYNCHRONIZE_ROUTINE, PVOID);
typedef KIRQL (*ACQUIRE)(PKINTERRUPT);
typedef VOID (*RELEASE)(PKINTERRUPT, KIRQL);

static int calls[4], claim[4], order[8], orderCount;
static KIRQL seenIrql[4];
static int seenMasked;
static BOOLEAN isr(PKINTERRUPT i, PVOID context)
{
    int n = (int)(ULONG_PTR)context;
    (void)i;
    ++calls[n];
    seenIrql[n] = WkIrql;
    if (orderCount < 8) order[orderCount++] = n;
    return claim[n] ? TRUE : FALSE;
}

static KIRQL syncIrql;
static BOOLEAN syncRoutine(PVOID context)
{
    syncIrql = WkIrql;
    seenMasked = masked;
    return context == (PVOID)9;
}

int main(void)
{
    CONNECT connect = (CONNECT)find("IoConnectInterrupt");
    DISCONNECT disconnect = (DISCONNECT)find("IoDisconnectInterrupt");
    ACQUIRE acquire = (ACQUIRE)find("KeAcquireInterruptSpinLock");
    RELEASE release = (RELEASE)find("KeReleaseInterruptSpinLock");
    PKINTERRUPT a = NULL, b = NULL, c = NULL, d = NULL;
    KIRQL old, inner;

    /* The first connection virtualizes the IRQ, shared, with reference data. */
    CHECK(connect(&a, isr, (PVOID)1, NULL, 11, 16, 17, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
    CHECK(virtualized[11] == 1 && unmasked[11] == 1);
    CHECK(lastDescriptor.VID_IRQ_Number == 11 && lastDescriptor.VID_IRET_Time_Out == 500);
    CHECK(lastDescriptor.VID_Options == (WK_VPICD_OPT_CAN_SHARE | WK_VPICD_OPT_REF_DATA));
    CHECK(lastDescriptor.VID_Hw_Int_Proc == (unsigned long)(ULONG_PTR)WkVpicdHardwareThunk);
    /* A second on the same line joins it; no second virtualization. */
    CHECK(connect(&b, isr, (PVOID)2, NULL, 11, 18, 18, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
    CHECK(virtualized[11] == 1);
    /* One that will not share is refused there. */
    CHECK(connect(&c, isr, (PVOID)3, NULL, 11, 16, 16, LevelSensitive, FALSE, 1, FALSE) == STATUS_INVALID_PARAMETER);
    /* Bad vector, and VPICD's refusal. */
    CHECK(connect(&c, isr, (PVOID)3, NULL, 16, 16, 16, LevelSensitive, TRUE, 1, FALSE) == STATUS_INVALID_PARAMETER);
    refuse = 1;
    CHECK(connect(&c, isr, (PVOID)3, NULL, 5, 16, 16, LevelSensitive, TRUE, 1, FALSE) == STATUS_INVALID_PARAMETER);
    refuse = 0;
    /* A non-shareable owner refuses any joiner. */
    CHECK(connect(&d, isr, (PVOID)3, NULL, 5, 20, 20, Latched, FALSE, 1, FALSE) == STATUS_SUCCESS);
    CHECK(connect(&c, isr, (PVOID)0, NULL, 5, 20, 20, Latched, TRUE, 1, FALSE) == STATUS_INVALID_PARAMETER);

    /* A line with one interrupt goes back to its default owner when it leaves. */
    {
        PKINTERRUPT e = NULL;
        CHECK(connect(&e, isr, (PVOID)0, NULL, 9, 16, 16, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
        disconnect(e);
        CHECK(maskedIrq[9] == 1 && defaulted[9] == 1);
    }
    WkIrql = PASSIVE_LEVEL;
    /* Dispatch, entered with the record VPICD was given for IRQ 11. */
    {
        PKINTERRUPT f = NULL;
        unsigned long ref;
        disconnect(a); disconnect(b);
        CHECK(maskedIrq[11] == 1 && defaulted[11] == 1);
        CHECK(connect(&a, isr, (PVOID)1, NULL, 11, 16, 17, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
        ref = lastDescriptor.VID_Hw_Int_Ref;
        CHECK(connect(&b, isr, (PVOID)2, NULL, 11, 18, 19, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
        CHECK(connect(&f, isr, (PVOID)0, NULL, 11, 16, 16, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
        claim[0] = 1; claim[1] = 0; claim[2] = 1;
        memset(calls, 0, sizeof(calls)); orderCount = 0;
        CHECK(WkIrqDispatch(ref) == 1);
        CHECK(orderCount == 2 && order[0] == 1 && order[1] == 2 && calls[0] == 0);
        CHECK(seenIrql[1] == 18 && seenIrql[2] == 18);
        CHECK(WkIrql == PASSIVE_LEVEL);
        CHECK(eois[11] == 1);
        /* Nobody claims: no EOI, VPICD passes it on. */
        claim[0] = claim[1] = claim[2] = 0;
        orderCount = 0;
        CHECK(WkIrqDispatch(ref) == 0);
        CHECK(orderCount == 3 && eois[11] == 1);
        wdmLevel = WK_WDM_IMPLEMENTED_600;
        CHECK(WkIrqDispatch(ref) == 0);
        CHECK(seenIrql[1] == 18 && seenIrql[2] == 19);
        CHECK(WkIrql == PASSIVE_LEVEL);
        wdmLevel = WK_WDM_IMPLEMENTED;
        /* Synchronization masks and raises to the synchronize level. */
        masked = 0;
        CHECK(((SYNC)find("KeSynchronizeExecution"))(a, syncRoutine, (PVOID)9) == TRUE);
        CHECK(syncIrql == 17 && seenMasked == 1 && masked == 0 && WkIrql == PASSIVE_LEVEL);
        old = acquire(b);
        CHECK(old == PASSIVE_LEVEL && WkIrql == 19 && masked == 1);
        release(b, old);
        CHECK(WkIrql == PASSIVE_LEVEL && masked == 0);
        /* Distinct interrupts on different lines can nest. */
        old = acquire(a);
        inner = acquire(d);
        CHECK(old == PASSIVE_LEVEL && inner == 17 && WkIrql == 20 && masked == 1);
        release(d, inner);
        CHECK(WkIrql == 17 && masked == 1);
        release(a, old);
        CHECK(WkIrql == PASSIVE_LEVEL && masked == 0);
        /* Distinct interrupts on shared IRQ 11 must unwind the same way. */
        old = acquire(a);
        inner = acquire(b);
        CHECK(old == PASSIVE_LEVEL && inner == 17 && WkIrql == 19 && masked == 1);
        release(b, inner);
        CHECK(WkIrql == 17 && masked == 1);
        release(a, old);
        CHECK(masked == 0 && WkIrql == PASSIVE_LEVEL);
        /* Disconnection: the line stays until its last interrupt goes. */
        disconnect(b);
        CHECK(maskedIrq[11] == 1);
        claim[0] = 1;
        orderCount = 0;
        CHECK(WkIrqDispatch(ref) == 1 && orderCount == 2 && order[0] == 1 && order[1] == 0);
        disconnect(a);
        disconnect(f);
        CHECK(maskedIrq[11] == 2 && defaulted[11] == 2);
    }
    /* VPICD 3.x (record 0009, section 3.2): no reference data; the handler
     * finds its line by the IRQ handle. */
    {
        PKINTERRUPT e = NULL;
        platformKind = WK_PLATFORM_3X;
        memset(&lastDescriptor, 0, sizeof(lastDescriptor));
        CHECK(connect(&e, isr, (PVOID)3, NULL, 7, 16, 16, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
        CHECK(lastDescriptor.VID_Options == WK_VPICD_OPT_CAN_SHARE);
        CHECK(lastDescriptor.VID_Hw_Int_Proc == (unsigned long)(ULONG_PTR)WkVpicdHardwareThunk31);
        CHECK(lastDescriptor.VID_Hw_Int_Ref == 0 && lastDescriptor.VID_IRET_Time_Out == 500);
        calls[3] = 0; claim[3] = 1;
        CHECK(WkIrqDispatchByHandle(7 + 0x100) == 1 && calls[3] == 1);
        claim[3] = 0;
        CHECK(WkIrqDispatchByHandle(7 + 0x100) == 0 && calls[3] == 2);
        CHECK(WkIrqDispatchByHandle(9 + 0x100) == 0 && calls[3] == 2);   /* not a line of ours */
        disconnect(e);
        CHECK(WkIrqDispatchByHandle(7 + 0x100) == 0 && calls[3] == 2);   /* gone with its last interrupt */
        platformKind = WK_PLATFORM_95;
    }
    /* For drivers that ask the HAL (design record 0025, section 3.4): the
     * vector and IRQL of the second stage's start IRP, passed back to
     * IoConnectInterrupt; bus addresses as their own translation. */
    {
        typedef ULONG (*VECTOR)(INTERFACE_TYPE, ULONG, ULONG, ULONG, PKIRQL, PKAFFINITY);
        typedef BOOLEAN (*TRANSLATE)(INTERFACE_TYPE, ULONG, PHYSICAL_ADDRESS, PULONG, PPHYSICAL_ADDRESS);
        VECTOR vector = (VECTOR)find("HalGetInterruptVector");
        TRANSLATE translate = (TRANSLATE)find("HalTranslateBusAddress");
        static const INTERFACE_TYPE pc[] = { Internal, Isa, Eisa, PCIBus };
        PKINTERRUPT g = NULL;
        KIRQL irql = 0xff;
        KAFFINITY affinity = 99;
        PHYSICAL_ADDRESS bus, out;
        ULONG space, v;
        unsigned t;
        for (t = 0; t < 4; ++t) {
            irql = 0xff; affinity = 99;
            CHECK(vector(pc[t], 0, 10, 10, &irql, &affinity) == 0x3a && irql == 17 && affinity == 1);
            irql = 0xff; affinity = 99;
            CHECK(vector(pc[t], 0, 0, 0, &irql, &affinity) == (pc[t] == PCIBus ? 0 : 0x30) &&
                  irql == (pc[t] == PCIBus ? 0 : 27) && affinity == (pc[t] == PCIBus ? 0 : 1));
            CHECK(vector(pc[t], 0, 15, 15, &irql, &affinity) == 0x3f && irql == 12);
        }
        irql = 0xff; affinity = 99;
        CHECK(vector(Isa, 0, 16, 16, &irql, &affinity) == 0 && irql == 0 && affinity == 0);
        irql = 0xff; affinity = 99;
        CHECK(vector(MicroChannel, 0, 5, 5, &irql, &affinity) == 0 && irql == 0 && affinity == 0);
        CHECK(vector(TurboChannel, 0, 5, 5, &irql, &affinity) == 0);
        CHECK(vector(Isa, 0, 5, 5, NULL, &affinity) == 0);
        CHECK(vector(Isa, 0, 2, 2, &irql, &affinity) == 0x39 && irql == 18 && affinity == 1);
        CHECK(vector(Internal, 0, 2, 2, &irql, &affinity) == 0 && !irql && !affinity);
        CHECK(vector(Isa, 1, 5, 5, &irql, &affinity) == 0 && !irql && !affinity);
        CHECK(vector(PCIBus, 3, 10, 10, &irql, &affinity) == 0x3a && irql == 17 && affinity == 1);
        CHECK(vector(PCIBus, 3, 10, 8, &irql, &affinity) == 0x3a && irql == 17 && affinity == 1);
        CHECK(vector(PCIBus, 3, 11, 11, &irql, &affinity) == 0 && !irql && !affinity);
        v = vector(PCIBus, 0, 6, 6, &irql, &affinity);
        CHECK(v == 0x36);
        CHECK(connect(&g, isr, (PVOID)0, NULL, 0x40, irql, irql, LevelSensitive, TRUE, affinity, FALSE) == STATUS_INVALID_PARAMETER);
        CHECK(connect(&g, isr, (PVOID)0, NULL, v, irql, irql, LevelSensitive, TRUE, affinity, FALSE) == STATUS_SUCCESS);
        CHECK(virtualized[6] == 1 && unmasked[6] == 1);
        CHECK(WkIrqConnected((1U << 6) | (1U << 9)) == (1U << 6));
        disconnect(g);
        CHECK(WkIrqConnected(1U << 6) == 0);
        vmm4Version = 0x040a;
        CHECK(vector(Isa, 0, 10, 10, &irql, &affinity) == 10 && irql == 17 && affinity == 1);
        CHECK(connect(&g, isr, (PVOID)0, NULL, 0x3a, irql, irql, LevelSensitive, TRUE, affinity, FALSE) == STATUS_INVALID_PARAMETER);
        CHECK(vector(Isa, 0, 10, 8, &irql, &affinity) == 0 && !irql && !affinity);
        vmm4Version = 0x0400;

        for (t = 0; t < 4; ++t) {
            bus.QuadPart = 0xfebf0000LL; space = 0; out.QuadPart = 1;
            CHECK(translate(pc[t], 0, bus, &space, &out) && out.QuadPart == 0xfebf0000LL && space == 0);
            bus.QuadPart = 0x3f8; space = 1; out.QuadPart = 1;
            CHECK(translate(pc[t], 0, bus, &space, &out) && out.QuadPart == 0x3f8 && space == 1);
        }
        bus.QuadPart = 0xffff; space = 1;
        CHECK(translate(Isa, 0, bus, &space, &out) && out.QuadPart == 0xffff);
        bus.QuadPart = 0x10000; space = 1; out.QuadPart = 1;
        CHECK(!translate(Isa, 0, bus, &space, &out) && out.QuadPart == 1);
        bus.QuadPart = 0x100000000LL; space = 0;
        CHECK(!translate(PCIBus, 0, bus, &space, &out) && out.QuadPart == 1);
        bus.QuadPart = 0x1000; space = 2;
        CHECK(!translate(PCIBus, 0, bus, &space, &out) && space == 2);
        space = 0;
        CHECK(!translate(MicroChannel, 0, bus, &space, &out));
        CHECK(!translate(PCIBus, 0, bus, NULL, &out) && !translate(PCIBus, 0, bus, &space, NULL));
        bus.QuadPart = 0x3400; space = 1;
        CHECK(translate(PCIBus, 3, bus, &space, &out) && out.QuadPart == 0x3400 && space == 1);
        out.QuadPart = 1;
        CHECK(!translate(PCIBus, 4, bus, &space, &out) && out.QuadPart == 1);
        CHECK(!translate(Isa, 1, bus, &space, &out) && out.QuadPart == 1);
    }
    /* Record 0120, section 3.6: a line keeps one mode; a latched line calls
     * every routine and is EOIed once; a level-sensitive line still ends at
     * the first claim. */
    {
        PKINTERRUPT g = NULL, h = NULL, k = NULL;
        unsigned long ref;
        int eoiBefore;
        CHECK(connect(&g, isr, (PVOID)1, NULL, 13, 16, 16, Latched, TRUE, 1, FALSE) == STATUS_SUCCESS);
        ref = lastDescriptor.VID_Hw_Int_Ref;
        CHECK(connect(&k, isr, (PVOID)2, NULL, 13, 16, 16, LevelSensitive, TRUE, 1, FALSE) == STATUS_INVALID_PARAMETER);
        CHECK(connect(&h, isr, (PVOID)2, NULL, 13, 16, 16, Latched, TRUE, 1, FALSE) == STATUS_SUCCESS);
        claim[1] = 1; claim[2] = 1;
        memset(calls, 0, sizeof(calls)); orderCount = 0;
        eoiBefore = eois[13];
        CHECK(WkIrqDispatch(ref) == 1);
        CHECK(calls[1] == 1 && calls[2] == 1 && orderCount == 2 && order[0] == 1 && order[1] == 2);
        CHECK(eois[13] == eoiBefore + 1 && WkIrql == PASSIVE_LEVEL);
        /* Only the later routine claims: still called, still one EOI. */
        claim[1] = 0;
        CHECK(WkIrqDispatch(ref) == 1 && calls[1] == 2 && calls[2] == 2 && eois[13] == eoiBefore + 2);
        /* Only the first claims: the later one is still called, the answer
         * stays claimed (not the last routine's), one EOI. */
        claim[1] = 1; claim[2] = 0;
        CHECK(WkIrqDispatch(ref) == 1 && calls[1] == 3 && calls[2] == 3 && eois[13] == eoiBefore + 3);
        claim[1] = 0;
        CHECK(WkIrqDispatch(ref) == 0 && calls[1] == 4 && calls[2] == 4 && eois[13] == eoiBefore + 3);
        disconnect(h);
        disconnect(g);
        /* A level-sensitive line refuses a latched joiner. */
        CHECK(connect(&g, isr, (PVOID)1, NULL, 14, 16, 16, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
        CHECK(connect(&k, isr, (PVOID)2, NULL, 14, 16, 16, Latched, TRUE, 1, FALSE) == STATUS_INVALID_PARAMETER);
        disconnect(g);
    }
    /* The gate closed at System_Exit (design record 0038, section 3.5):
     * nothing is called or claimed after it. */
    {
        PKINTERRUPT g = NULL;
        unsigned long ref;
        CHECK(connect(&g, isr, (PVOID)1, NULL, 12, 16, 16, LevelSensitive, TRUE, 1, FALSE) == STATUS_SUCCESS);
        ref = lastDescriptor.VID_Hw_Int_Ref;
        claim[1] = 1;
        calls[1] = 0;
        CHECK(WkIrqDispatch(ref) == 1 && calls[1] == 1);
        WkIrqStop();
        CHECK(WkIrqConnected(1U << 12) == 0);
        CHECK(WkIrqDispatch(ref) == 0 && calls[1] == 1 && WkIrql == PASSIVE_LEVEL);
        disconnect(g);
    }
    disconnect(d);
    CHECK(maskedIrq[5] == 1);
    CHECK(blocksOut == 0);
    if (failures) {
        printf("FAIL: %d of %d interrupt checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d interrupt checks: one VPICD virtualization per IRQ, shared joins and refusals, ISRs in order "
           "until one claims on a level-sensitive line and every ISR on a latched one, a joiner of another mode refused (design record 0120), EOI once and only when claimed, synchronization and the interrupt lock "
           "masked at the synchronize level, nested locks restore the mask and IRQL on shared and different lines, "
           "the IRQ released with its last interrupt, VPICD 3.x\'s descriptor and its line found by handle, HalGetInterruptVector\'s vector and IRQL connected and HalTranslateBusAddress (design record 0025), nothing called or claimed after the gate closes at the exit (design record 0038), nothing leaked.\n", checks);
    return 0;
}
