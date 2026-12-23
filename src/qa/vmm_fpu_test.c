/* Host test of the VMM backend's floating-point pairs (src/kernel/vxd_fpu.c;
 * design record 0184, section 4): the levels served and refused, the save
 * of the image VMCPD left live and the put-back of exactly TS and NE, the
 * trusted stack's restore order and its stops, the 0x104 checks, the pool,
 * and the facts read at stage-2 start. The processor is a model of the
 * live image, CR0 and CR4; the stop is caught and returns to the test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "vxd_host.h"
#include "wdmcpu.h"
#include "vxd_fpu.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

volatile KIRQL WkIrql;
volatile ULONG WkFpuDepth;
VOID (*WkFpuStopHook)(ULONG, ULONG_PTR, ULONG_PTR);

static ULONG cr0 = 0x8000003bUL, cr4, live, masked, installs, threadsInstalled;
static ULONG vmcpdVersion = 0x0400, vmcpdCoprocessor = 3, vmmVersion = 0x0400, features = 0x4fUL;
static int vmcpdLoaded = 1, vmcpdAsked, allocateFails;
static PVOID hosted;
static ULONG_PTR native = 0x1234, vm = 0x5678;
static jmp_buf stopped;
static ULONG stopCode, stopKind;
static ULONG_PTR stopP2, stopP3, stopP4;
static int expectStop;

#define FRESH 0x0f0fUL

ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }
ULONG WkPlatDisable(VOID) { ULONG old = masked; masked = 1; return old ? 0 : WK_PLAT_INTERRUPT_FLAG; }
VOID WkPlatRestore(ULONG token) { if (token & WK_PLAT_INTERRUPT_FLAG) masked = 0; }
VOID WkPlatDebug(PCSTR text) { (void)text; }
ULONG WkFormat(char *buffer, ULONG size, PCSTR format, va_list arguments)
{
    return (ULONG)vsnprintf(buffer, size, format, arguments);
}
VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info) { info->Features = features; info->Cr4 = cr4; }
int WkVxdLoaded(const char *name) { return !strcmp(name, "VMCPD") && vmcpdLoaded; }
ULONG WK_CDECL WkVmcpdVersion(PULONG coprocessor)
{
    ++vmcpdAsked;
    *coprocessor = vmcpdCoprocessor;
    return vmcpdVersion;
}
VOID WK_CDECL WkPlatInstallSwitchCounters(ULONG threads) { ++installs; threadsInstalled = threads; }
static unsigned char heap[WK_FPU_SLOTS * WK_FPU_IMAGE + 64];
PVOID WkPlatAllocate(ULONG bytes) { CHECK(bytes <= sizeof(heap)); return allocateFails ? NULL : heap + 3; }
PVOID WkSchedCurrentThread(VOID) { return hosted; }
ULONG_PTR WkPlatCurrentThread(VOID) { return native; }
ULONG_PTR WkPlatCurrentVm(VOID) { return vm; }

/* The model of vxd_plat.asm's primitives: called masked. */
ULONG WK_CDECL WkPlatFpuTake(PVOID image, ULONG checkCr4)
{
    ULONG kept;
    CHECK(masked);
    if ((cr0 & 4) || (checkCr4 && (cr4 & 0x200))) return WK_FPU_REFUSED;
    kept = cr0 & (WK_CR0_TS | WK_CR0_NE);
    cr0 = (cr0 & ~WK_CR0_TS) | WK_CR0_NE;
    memcpy(image, &live, sizeof(live));
    live = FRESH;
    return kept;
}
VOID WK_CDECL WkPlatFpuGive(PVOID image, ULONG kept)
{
    CHECK(masked);
    memcpy(&live, image, sizeof(live));
    cr0 = (cr0 & ~(WK_CR0_TS | WK_CR0_NE)) | (kept & (WK_CR0_TS | WK_CR0_NE));
}
ULONG WK_CDECL WkPlatFpuTsSet(VOID) { return cr0 & WK_CR0_TS; }

VOID NTAPI WkVxdBugCheckEx(ULONG code, ULONG_PTR p1, ULONG_PTR p2, ULONG_PTR p3, ULONG_PTR p4)
{
    if (!expectStop) {
        printf("FAIL: an unexpected stop %lx %lx\n", (unsigned long)code, (unsigned long)p1);
        exit(1);
    }
    stopCode = code;
    stopKind = (ULONG)p1;
    stopP2 = p2;
    stopP3 = p3;
    stopP4 = p4;
    CHECK(expectStop);
    CHECK(!masked);
    longjmp(stopped, 1);
}

#ifndef WK_FPU_SOURCE
#define WK_FPU_SOURCE "../kernel/vxd_fpu.c"
#endif
#include WK_FPU_SOURCE

static VOID reset(VOID)
{
    started = usable = poolFailed = cr4Exists = FALSE;
    pool = NULL;
    freeMask = 0;
    WkFpuDepth = 0;
    sequence = 0;
    memset(stack, 0, sizeof(stack));
    memset(logged, 0, sizeof(logged));
    masked = 0;
    WkIrql = DISPATCH_LEVEL;
    hosted = NULL;
    native = 0x1234;
    vm = 0x5678;
    expectStop = 0;
    WkFpuStart();
}

/* A restore expected to stop: TRUE when it did, with stopKind and the rest. */
static BOOLEAN restoreStops(ULONG *buffer)
{
    expectStop = 1;
    stopCode = 0;
    if (setjmp(stopped)) {
        expectStop = 0;
        return stopCode == WK_INVALID_FLOATING_POINT_STATE;
    }
    (void)WkVxdKeRestoreFloatingPointState(buffer);
    expectStop = 0;
    return FALSE;
}

static BOOLEAN saveStops(ULONG *buffer)
{
    expectStop = 1;
    stopCode = 0;
    if (setjmp(stopped)) {
        expectStop = 0;
        return stopCode == WK_INVALID_FLOATING_POINT_STATE;
    }
    (void)WkVxdKeSaveFloatingPointState(buffer);
    expectStop = 0;
    return FALSE;
}

static void testLevels(void)
{
    ULONG a[8] = { 0 };
    reset();
    CHECK(usable && installs && threadsInstalled && WkFpuNoSwitch == 1);
    WkIrql = PASSIVE_LEVEL;
    CHECK(WkVxdKeSaveFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT && !WkFpuDepth && !a[0]);
    WkIrql = APC_LEVEL;
    CHECK(WkVxdKeSaveFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT);
    WkIrql = DISPATCH_LEVEL + 1;
    CHECK(WkVxdKeSaveFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT && !WkFpuDepth);
    /* A restore of a refused save is a status, at any IRQL. */
    CHECK(WkVxdKeRestoreFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT);
    WkIrql = DISPATCH_LEVEL;
    CHECK(WkVxdKeRestoreFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT);
    CHECK(WkVxdKeSaveFloatingPointState(NULL) == WK_ILLEGAL_FLOAT_CONTEXT);
}

static void testImage(void)
{
    ULONG a[8] = { 0 }, b[8] = { 0 }, c[8] = { 0 };
    reset();
    cr0 = 0x8000003bUL | WK_CR0_TS;   /* TS set: the image is VMCPD's last owner's */
    cr0 &= ~WK_CR0_NE;
    live = 0xaaaa;
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    CHECK(!(cr0 & WK_CR0_TS) && (cr0 & WK_CR0_NE) && live == FRESH && WkFpuDepth == 1 && !masked);
    CHECK(a[0] == WK_FPU_TAG_OPEN && a[1] == 1 && a[2] == WK_FPU_VALID);
    CHECK(WkFpuRefuseService("test"));
    live = 0xbbbb;                    /* the caller's own registers */
    CHECK(WkVxdKeSaveFloatingPointState(b) == STATUS_SUCCESS && live == FRESH && WkFpuDepth == 2);
    live = 0xcccc;
    CHECK(WkVxdKeSaveFloatingPointState(c) == STATUS_SUCCESS && WkFpuDepth == 3);
    CHECK(WkVxdKeRestoreFloatingPointState(c) == STATUS_SUCCESS && live == 0xcccc && c[0] == WK_FPU_TAG_DONE);
    CHECK(!(cr0 & WK_CR0_TS));        /* the inner pair kept TS clear */
    CHECK(WkVxdKeRestoreFloatingPointState(b) == STATUS_SUCCESS && live == 0xbbbb);
    CHECK(WkVxdKeRestoreFloatingPointState(a) == STATUS_SUCCESS && live == 0xaaaa);
    CHECK((cr0 & WK_CR0_TS) && !(cr0 & WK_CR0_NE) && !WkFpuDepth && !WkFpuRefuseService("test"));
    CHECK(freeMask == 0xffffffffUL);
    /* Restored already, and a stale 'WKFX' buffer: statuses. */
    CHECK(WkVxdKeRestoreFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT);
    cr0 = 0x8000003bUL;
}

static void testOrder(void)
{
    ULONG a[8] = { 0 }, b[8] = { 0 };
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    CHECK(WkVxdKeSaveFloatingPointState(b) == STATUS_SUCCESS);
    CHECK(restoreStops(a) && stopKind == 0 && stopP3 == 0);       /* outer before inner */
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    CHECK(saveStops(a) && stopKind == 0 && stopP3 == 1);          /* a buffer already active */
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    a[0] = 0;                                                      /* damaged tag */
    CHECK(restoreStops(a) && stopKind == 0);
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    a[1] += 1;                                                     /* stale sequence */
    CHECK(restoreStops(a) && stopKind == 0);
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    WkIrql = DISPATCH_LEVEL + 5;                                   /* a valid save at DIRQL */
    CHECK(restoreStops(a) && stopKind == 1 && stopP2 == DISPATCH_LEVEL && stopP3 == DISPATCH_LEVEL + 5);
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    WkIrql = PASSIVE_LEVEL;
    CHECK(restoreStops(a) && stopKind == 1);
    reset();
    hosted = (PVOID)&testOrder;
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    hosted = NULL;                                                 /* another owner */
    CHECK(restoreStops(a) && stopKind == 2);
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    native = 0x9999;                                               /* a native owner moved */
    CHECK(restoreStops(a) && stopKind == 2);
}

static void testChanged(void)
{
    ULONG a[8] = { 0 };
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    vm = 0x1111;
    CHECK(restoreStops(a) && stopKind == WK_FPU_STOP_CHANGED && stopP2 == 1 && stopP3 != vm && stopP4 == vm);
    reset();
    hosted = (PVOID)&testChanged;
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    native = 0x2222;                                               /* the VMM thread under a hosted owner */
    CHECK(restoreStops(a) && stopKind == WK_FPU_STOP_CHANGED && stopP2 == 2 && stopP3 != native && stopP4 == native);
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    cr0 |= WK_CR0_TS;                                              /* something set TS during the pair */
    CHECK(restoreStops(a) && stopKind == WK_FPU_STOP_CHANGED && stopP2 == 3 && !stopP3 && stopP4 == WK_CR0_TS);
    cr0 &= ~WK_CR0_TS;
    /* Back to the VMM with a pair open: the owner and the depth. */
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    expectStop = 1;
    stopCode = 0;
    if (!setjmp(stopped)) WkFpuReturnStop();
    expectStop = 0;
    CHECK(stopCode == WK_INVALID_FLOATING_POINT_STATE && stopKind == WK_FPU_STOP_RETURN && stopP2 == native && stopP3 == 1);
    /* A failing check of 4.3 wins over 0x104. */
    reset();
    CHECK(WkVxdKeSaveFloatingPointState(a) == STATUS_SUCCESS);
    vm = 0x1111;
    WkIrql = PASSIVE_LEVEL;
    CHECK(restoreStops(a) && stopKind == 1);
}

static void testPool(void)
{
    ULONG buffers[WK_FPU_SLOTS + 1][8];
    ULONG i;
    memset(buffers, 0, sizeof(buffers));
    reset();
    for (i = 0; i < WK_FPU_SLOTS; ++i)
        CHECK(WkVxdKeSaveFloatingPointState(buffers[i]) == STATUS_SUCCESS);
    CHECK(WkVxdKeSaveFloatingPointState(buffers[WK_FPU_SLOTS]) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(WkFpuDepth == WK_FPU_SLOTS && !buffers[WK_FPU_SLOTS][0]);
    for (i = WK_FPU_SLOTS; i--;)
        CHECK(WkVxdKeRestoreFloatingPointState(buffers[i]) == STATUS_SUCCESS);
    CHECK(!WkFpuDepth && !masked);
    allocateFails = 1;
    reset();
    allocateFails = 0;
    CHECK(WkVxdKeSaveFloatingPointState(buffers[0]) == STATUS_INSUFFICIENT_RESOURCES && !WkFpuDepth);
}

static void testFacts(void)
{
    ULONG a[8] = { 0 };
    /* EM set at the save: refused, nothing changed. */
    reset();
    cr0 |= 4;
    live = 0x7777;
    CHECK(WkVxdKeSaveFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT && live == 0x7777 && !WkFpuDepth &&
          !masked && freeMask == 0xffffffffUL);
    cr0 &= ~4UL;
    /* OSFXSR set later, where CR4 exists: refused at the save. */
    cr4 = 0x200;
    CHECK(WkVxdKeSaveFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT);
    /* ... and at the start: not usable. */
    reset();
    CHECK(!usable);
    cr4 = 0;
    features = 0;                      /* no CPUID */
    reset();
    CHECK(!usable && WkVxdKeSaveFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT);
    features = 0x4f;
    vmcpdLoaded = 0;
    reset();
    CHECK(!usable);
    vmcpdLoaded = 1;
    vmcpdCoprocessor = 0;
    reset();
    CHECK(!usable);
    vmcpdCoprocessor = 3;
    vmcpdVersion = 0x0302;
    reset();
    CHECK(!usable);
    vmcpdVersion = 0x0400;
    /* VMM 3.x: VMCPD is not asked, CPUID decides; no thread counter. */
    vmmVersion = 0x030a;
    vmcpdAsked = 0;
    WkFpuNoSwitch = 0;
    reset();
    CHECK(usable && !vmcpdAsked && !threadsInstalled && WkFpuNoSwitch == 0);
    vmmVersion = 0x0400;
    reset();
    CHECK(usable && vmcpdAsked);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    testLevels();
    testImage();
    testOrder();
    testChanged();
    testPool();
    testFacts();
    printf("vmm_fpu_test: %d of %d checks failed\n", failures, checks);
    return failures != 0;
}
