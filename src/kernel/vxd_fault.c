/* Ring-0 exception decoding for the VMM backend.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_fault.h"

/* These traps save the following EIP, which may equal the range's end. */
int WkFaultInRange(unsigned int vector, unsigned int ip, unsigned int start, unsigned int end)
{
    if (vector == 1) return ip >= start && ip <= end;
    if (vector == 3 || vector == 4) return ip > start && ip <= end;
    return ip >= start && ip < end;
}

/* Only Windows 95's VMM 4.00 has the frame and hook paths read here. */
int WkFaultHooksSupported(int platform95, unsigned int version)
{
    return platform95 && version == 0x0400;
}

/* KERNEL.DOC describes Hook_VMM_Fault, but the ring-0 frame and hook
 * depth are private. Retail RTM and OSR2 locked object 1 push DS/ES/FS/GS
 * at +0415h..+0423h, align ESP at +0425h, and call the table at +042ah:
 * 14h bytes below aligned EBP. The debug VMM at +0579h..+05d1h saves
 * three more words (SS, [EBX+14h], ESI), giving 20h there. Accept the
 * retail depth only. A hook that calls us adds a return word. */
int WkFaultCanRedirect(const WK_FAULT *fault, unsigned int cs, unsigned int key,
    unsigned int start, unsigned int end)
{
    return (fault->Vector == 1 || fault->Vector == 3 || fault->Vector == 4) &&
        key <= 0xffffffffU - 0x14 - WK_FAULT_ESP_BYTES &&
        WkFaultValid(fault, cs, key + 0x14 + WK_FAULT_ESP_BYTES, start, end);
}

/* The debug VMM's default #DB and #BP handler at +4eedh resumes without
 * entering a range. Its #OF dispatch at +4dc7h looks up the following EIP,
 * which may lie outside the INTO instruction's range. Clear TF before
 * IRET to the #DB stub to avoid trapping again. */
void WkFaultRedirectTrap(WK_FAULT_SLOT *slot, unsigned int *frame)
{
    const WK_FAULT *fault = &slot->Fault;
    if (fault->Vector == 1) frame[WK_FAULT_FLAGS] &= ~WK_FAULT_TF;
    slot->Key = 0;
    slot->Ready = 1;
    frame[WK_FAULT_EIP] = fault->Target;
}

int WkFaultReady(WK_FAULT_SLOT *slot, unsigned int redirected)
{
    slot->Ready = redirected == slot->Fault.Target;
    return slot->Ready;
}

int WkFaultTake(WK_FAULT_SLOT *slots, unsigned int target, unsigned int esp, WK_FAULT *fault)
{
    unsigned int i;
    for (i = 0; i < WK_FAULT_SLOTS; ++i) {
        WK_FAULT_SLOT *slot = &slots[i];
        if (!slot->Ready || slot->Fault.Esp != esp) continue;
        slot->Ready = 0;
        if (slot->Fault.Target != target) continue;
        *fault = slot->Fault;
        return 1;
    }
    return 0;
}

int WkFaultValid(const WK_FAULT *fault, unsigned int cs, unsigned int esp,
    unsigned int start, unsigned int end)
{
    /* The continuation address must be known, including after INT 3
     * backs up to the breakpoint instruction. */
    return fault->Vector != WK_FAULT_UNKNOWN && fault->Eip > (fault->Vector == 3 ? 1U : 0U) &&
        cs && !(cs & 3) && (fault->Cs & 0xffff) == cs && fault->Esp == esp &&
        WkFaultInRange(fault->Vector, fault->Eip, start, end) &&
        (fault->Flags & 0x20002) == 2;
}

/* IA-32 instruction format: 15 bytes including prefixes. Read only bytes
 * consumed by the decoder, including when the instruction spans pages. */
typedef struct WK_DIVIDE {
    WK_FAULT_READ Read;
    void *Opaque;
    unsigned int Ip, Left;
} WK_DIVIDE;

static int next(WK_DIVIDE *d, unsigned int bytes, unsigned int *value)
{
    if (d->Left < bytes || d->Ip > 0xffffffffU - (bytes - 1) ||
        !d->Read(d->Opaque, WK_FAULT_CS_SEG, d->Ip, bytes, value)) return 0;
    d->Ip += bytes;
    d->Left -= bytes;
    return 1;
}

static int address16(WK_DIVIDE *d, const unsigned int *reg, unsigned int mod,
    unsigned int rm, unsigned int *address, unsigned int *segment)
{
    static const unsigned char base[] = {3, 3, 5, 5, 6, 7, 5, 3};
    unsigned int disp = 0, value = 0;
    if (mod || rm != 6) {
        value = reg[base[rm]];
        if (rm < 4) value += reg[6 + (rm & 1)];
        if (base[rm] == 5) *segment = WK_FAULT_SS;
    }
    if (mod == 1) {
        if (!next(d, 1, &disp)) return 0;
        if (disp & 0x80) disp -= 0x100;
    } else if (mod == 2 || (mod == 0 && rm == 6)) {
        if (!next(d, 2, &disp)) return 0;
    }
    *address = (value + disp) & 0xffff;
    return 1;
}

static int address32(WK_DIVIDE *d, const unsigned int *reg, unsigned int mod,
    unsigned int rm, unsigned int *address, unsigned int *segment)
{
    unsigned int disp = 0, value = 0;
    if (rm == 4) {
        unsigned int sib, index;
        if (!next(d, 1, &sib)) return 0;
        index = (sib >> 3) & 7;
        if (index != 4) value = reg[index] << (sib >> 6);
        rm = sib & 7;
    }
    if (mod || rm != 5) {
        value += reg[rm];
        if (rm == 4 || rm == 5) *segment = WK_FAULT_SS;
    }
    if (mod == 1) {
        if (!next(d, 1, &disp)) return 0;
        if (disp & 0x80) disp -= 0x100;
    } else if (mod == 2 || (mod == 0 && rm == 5)) {
        if (!next(d, 4, &disp)) return 0;
    }
    *address = value + disp;
    return 1;
}

int WkFaultDivideOverflow(unsigned int ip, const unsigned int *reg, WK_FAULT_READ read, void *opaque)
{
    WK_DIVIDE d;
    unsigned int op, modrm, mod, rm, width = 4, address, value;
    unsigned int segment = WK_FAULT_DS, override = 6;
    int shortAddress = 0;
    d.Read = read;
    d.Opaque = opaque;
    d.Ip = ip;
    d.Left = 15;
    for (;;) {
        if (!next(&d, 1, &op)) return 0;
        switch (op) {
        case 0x26: override = WK_FAULT_ES; continue;
        case 0x2e: override = WK_FAULT_CS_SEG; continue;
        case 0x36: override = WK_FAULT_SS; continue;
        case 0x3e: override = WK_FAULT_DS; continue;
        case 0x64: override = WK_FAULT_FS; continue;
        case 0x65: override = WK_FAULT_GS; continue;
        case 0x66: width = 2; continue;
        case 0x67: shortAddress = 1; continue;
        case 0xf2: case 0xf3: continue;
        }
        break;
    }
    if (op != 0xf6 && op != 0xf7) return 0;
    if (op == 0xf6) width = 1;
    if (!next(&d, 1, &modrm) || (modrm & 0x30) != 0x30) return 0;
    mod = modrm >> 6;
    rm = modrm & 7;
    if (mod == 3) {
        value = width == 1 && rm >= 4 ? reg[rm - 4] >> 8 : reg[rm];
    } else {
        if (shortAddress ? !address16(&d, reg, mod, rm, &address, &segment) :
                         !address32(&d, reg, mod, rm, &address, &segment)) return 0;
        if (override < 6) segment = override;
        if (!read(opaque, segment, address, width, &value)) return 0;
    }
    if (width == 1) value &= 0xff;
    if (width == 2) value &= 0xffff;
    /* The CPU already determined the division failed. A nonzero divisor
     * leaves quotient overflow as the other cause of #DE. */
    return value != 0;
}

unsigned int WkFaultBugCheck(const WK_FAULT *fault, int valid, WK_FAULT_READ read, void *opaque)
{
    unsigned int opcode;
    if (!valid) return 0;
    if (fault->Vector == 5) return 5;
    if (fault->Vector != 13) return 0;
    if (read(opaque, WK_FAULT_CS_SEG, fault->Eip, 2, &opcode) &&
        (opcode == 0x300f || opcode == 0x320f)) return 0;
    return 13;
}

/* i386 trap delivery: ReactOS 0.4.16, ntoskrnl/ke/i386/traphdlr.c
 * (KiTrap00/01/03/04/06/0EHandler) and exp.c (KiDispatchException).
 * Vectors 05h and 0Dh follow the kernel-mode paths of KiTrap05Handler
 * and KiTrap0DHandler. Only RDMSR and WRMSR reach here with a valid 0Dh
 * record. #DE distinguishes the two CPU causes where it can. */
void WkFaultInfo(const WK_FAULT *fault, int valid, int overflow, WK_FAULT_INFO *info)
{
    info->Code = 0xc0000005U;
    info->ContextEip = valid ? fault->Eip : 0;
    info->Address = info->ContextEip;
    info->Count = 0;
    info->Parameter[0] = info->Parameter[1] = info->Parameter[2] = 0;
    switch (fault->Vector) {
    case 0: info->Code = valid && overflow ? 0xc0000095U : 0xc0000094U; break;
    case 1: info->Code = 0x80000004U; break;
    case 3:
        info->Code = 0x80000003U;
        info->Count = 3;               /* KiDebugHandler: BREAKPOINT_BREAK (0), 0, 0 */
        /* INT 3 saves the next EIP. Both the exception address and the
         * i386 dispatch context describe the breakpoint instruction. */
        if (valid) info->Address = --info->ContextEip;
        break;
    case 4:
        info->Code = 0xc0000095U;
        if (valid) info->Address = info->ContextEip - 1;
        break;
    case 5: info->Code = 0xc000008cU; break;
    case 6: info->Code = 0xc000001dU; break;
    case 13:
        if (!valid) {
            info->Count = 2;
            info->Parameter[1] = 0xffffffffU;
        }
        break;
    case 14:
        if (valid) {
            info->Count = 2;
            info->Parameter[0] = (fault->Error >> 1) & 1;
            info->Parameter[1] = fault->Cr2;
        }
        break;
    }
}
