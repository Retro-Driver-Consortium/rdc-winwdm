/* Ring-0 exception records for the VMM backend (record 0007, section 4,
 * step 7).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_FAULT_H
#define WINWDM_VXD_FAULT_H

/* VMM.SYM names Hook_VMM_Fault in the debug VMM.VXD's object 12 at
 * 1f72h. Its table is called at locked object +05d1h. The common trap
 * prologue at +03a0h sets EBP after PUSHAD, with an error slot even for
 * vectors without a CPU error code. The range dispatcher at +4dc7h
 * replaces EBP+24h (EIP). CS is at +28h, EFLAGS at +2ch and the
 * error slot at +20h. The exit at +0611h restores the registers, skips
 * the error slot and IRETs to EBP+30h as the ring-0 stack pointer. These offsets are a reading of that image, not a DDK
 * ABI. The range entry checks the frame before using its saved state. */
#define WK_FAULT_ERROR 8
#define WK_FAULT_EIP 9
#define WK_FAULT_CS 10
#define WK_FAULT_FLAGS 11
#define WK_FAULT_ESP_BYTES 0x30
#define WK_FAULT_TF 0x100U

#define WK_FAULT_UNKNOWN 0xff
#define WK_FAULT_SLOTS 8

typedef struct WK_FAULT {
    unsigned int Vector, Esp, Eip, Cs, Flags, Error, Cr2, Target;
} WK_FAULT;

typedef struct WK_FAULT_SLOT {
    WK_FAULT Fault;
    unsigned int Key, Return, Frame;
    int Ready;
} WK_FAULT_SLOT;

typedef struct WK_FAULT_INFO {
    unsigned int Code, Address, ContextEip, Count, Parameter[3];
} WK_FAULT_INFO;

/* x86 register and segment-override encoding. */
enum { WK_FAULT_ES, WK_FAULT_CS_SEG, WK_FAULT_SS, WK_FAULT_DS, WK_FAULT_FS, WK_FAULT_GS };
typedef int (*WK_FAULT_READ)(void *opaque, unsigned int segment, unsigned int address,
    unsigned int bytes, unsigned int *value);

int WkFaultInRange(unsigned int vector, unsigned int ip, unsigned int start, unsigned int end);
int WkFaultHooksSupported(int platform95, unsigned int version);
int WkFaultCanRedirect(const WK_FAULT *fault, unsigned int cs, unsigned int key,
    unsigned int start, unsigned int end);
void WkFaultRedirectTrap(WK_FAULT_SLOT *slot, unsigned int *frame);
int WkFaultReady(WK_FAULT_SLOT *slot, unsigned int redirected);
int WkFaultTake(WK_FAULT_SLOT *slots, unsigned int target, unsigned int esp, WK_FAULT *fault);
int WkFaultValid(const WK_FAULT *fault, unsigned int cs, unsigned int esp,
    unsigned int start, unsigned int end);
int WkFaultDivideOverflow(unsigned int ip, const unsigned int *reg, WK_FAULT_READ read, void *opaque);
unsigned int WkFaultBugCheck(const WK_FAULT *fault, int valid, WK_FAULT_READ read, void *opaque);
void WkFaultInfo(const WK_FAULT *fault, int valid, int overflow, WK_FAULT_INFO *info);

#endif
