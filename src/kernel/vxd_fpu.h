/* Floating-point pairs on the VMM backend (design record 0184, section 4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_FPU_H
#define WINWDM_VXD_FPU_H

#define WK_FPU_SLOTS 32
#define WK_FPU_IMAGE 112             /* the 108-byte FNSAVE image, rounded */
#define WK_FPU_TAG_OPEN 0x50464B57UL /* 'WKFP' */
#define WK_FPU_TAG_DONE 0x58464B57UL /* 'WKFX' */
#define WK_FPU_VALID 1UL
#define WK_INVALID_FLOATING_POINT_STATE 0xE7UL
#define WK_FPU_STOP_SWITCH 0x100UL   /* section 4.2, item 1 */
#define WK_FPU_STOP_SERVICE 0x101UL  /* item 4 */
#define WK_FPU_STOP_DPC 0x102UL      /* item 3 */
#define WK_FPU_STOP_THREAD 0x103UL
#define WK_FPU_STOP_CHANGED 0x104UL  /* item 6 */
#define WK_FPU_STOP_RETURN 0x105UL   /* item 3: back to the VMM with a pair open */
#define WK_CR0_TS 0x8UL
#define WK_CR0_NE 0x20UL
#define WK_FPU_REFUSED 0x80000000UL  /* WkPlatFpuTake: EM or OSFXSR set */

/* The platform's primitives (vxd_plat.asm), called with interrupts masked.
 * Take: refuse if CR0.EM is set, or CR4.OSFXSR when checkCr4; otherwise
 * keep TS and NE, clear TS, set NE, FNSAVE into image, FNINIT, control
 * word 027Fh; answer the kept bits. Give: FNINIT, FRSTOR image, TS and NE
 * as kept. TsSet: CR0.TS now. */
ULONG WK_CDECL WkPlatFpuTake(PVOID image, ULONG checkCr4);
VOID WK_CDECL WkPlatFpuGive(PVOID image, ULONG kept);
ULONG WK_CDECL WkPlatFpuTsSet(VOID);
ULONG_PTR WK_CDECL WkPlatCurrentVm(VOID);
/* VMCPD_Get_Version: EAX, ECX into *coprocessor. VMM 4.x only. */
ULONG WK_CDECL WkVmcpdVersion(PULONG coprocessor);
/* Call_When_Task_Switched on every VMM, Call_When_Thread_Switched on 4.x,
 * each with a counter of vxd_plat.asm's (section 4.2, item 7). */
VOID WK_CDECL WkPlatInstallSwitchCounters(ULONG threads);
extern volatile ULONG WkFpuSwitches[4];   /* VM total, VM open, thread total, thread open */
extern volatile ULONG WkFpuNoSwitch;      /* Signal_Semaphore_No_Switch may stand in (4.x) */

VOID WkFpuStart(VOID);
VOID WkFpuExit(VOID);
BOOLEAN WkFpuUsable(VOID);
NTSTATUS NTAPI WkVxdKeSaveFloatingPointState(PVOID save);
NTSTATUS NTAPI WkVxdKeRestoreFloatingPointState(PVOID save);
/* Called by the gated thunks (vxd_seh.inc's FPGATE); never returns. */
VOID WK_CDECL WkFpuGateStop(ULONG service);
/* Called by an entry of the VMM's about to return with a pair open
 * (vxd_fpgate.inc's FPLEAVE); never returns. */
VOID WK_CDECL WkFpuReturnStop(VOID);
/* The failing wrappers' test (section 4.2, item 4), logged once. */
BOOLEAN WkFpuRefuseService(PCSTR what);

#endif
