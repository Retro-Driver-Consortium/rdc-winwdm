/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_XP_USER_FRAME_H
#define WH_XP_USER_FRAME_H

/* The image identity and the syscall entry's immediate operands qualify
 * these layout facts. See the Group 6 kernel image hashes and b3 handoff. */
typedef struct {
    ULONG Stamp, Checksum, Size, Entry;
    USHORT Initial, Trap, Previous, Attached;
    UCHAR Signature[11];
} WH_USER_FRAME_LAYOUT;

static __inline int whFrameWalkAllowed(const WH_USER_FRAME_LAYOUT *layout, ULONG flags, ULONG irql)
{
    if (flags == 1) return layout != NULL && irql < 2; /* DISPATCH_LEVEL */
    return WkXpWalkKernelAllowed(flags, irql);
}

static const WH_USER_FRAME_LAYOUT userFrameLayouts[] = {
    { 0x2c51c0e8, 0x000c967a, 0xc2000, 0x60d37, 0x178, 0, 0x1d4, 0x1ca,
      { 0x8b, 0x35, 0x24, 0xf1, 0xdf, 0xff, 0x8b, 0x5c, 0x24, 0x6c, 0x8b } },
    { 0x2e6a07f7, 0x000bcfce, 0xbe000, 0x38567, 0x168, 0, 0x1a8, 0x19e,
      { 0x8b, 0x35, 0x24, 0xf1, 0xdf, 0xff, 0x8b, 0x5c, 0x24, 0x6c, 0x8b } },
    { 0x2fc653bc, 0x000cec3e, 0xbbb80, 0x37f3d, 0x18, 0x128, 0x137, 0x159,
      { 0x8b, 0xec, 0x8b, 0x9e, 0x28, 0x01, 0x00, 0x00, 0x89, 0x5d, 0x3c } },
    { 0x3255a915, 0x000d90d0, 0xd3fc0, 0x3b49c, 0x18, 0x128, 0x137, 0x159,
      { 0x8b, 0xec, 0x8b, 0x9e, 0x28, 0x01, 0x00, 0x00, 0x89, 0x5d, 0x3c } }
};

static const WH_USER_FRAME_LAYOUT *userFrameLayout(ULONG stamp, ULONG checksum,
    ULONG size, const UCHAR *image)
{
    ULONG i, j;
    for (i = 0; i < sizeof(userFrameLayouts) / sizeof(userFrameLayouts[0]); ++i) {
        const WH_USER_FRAME_LAYOUT *p = &userFrameLayouts[i];
        if (p->Stamp != stamp || p->Checksum != checksum || p->Size != size) continue;
        for (j = 0; j < sizeof(p->Signature); ++j)
            if (p->Signature[j] != image[p->Entry + j]) return NULL;
        return p;
    }
    return NULL;
}

/* Offsets of the saved registers, validated from the syscall entry
 * pushes and the IRET operand frame of each qualified image. */
static int userTrapFits(ULONG_PTR trap, ULONG_PTR top, ULONG_PTR active)
{
    return !(trap & 3) && trap > active && trap < top && top - trap >= 0x7c &&
           top - active <= 0x10000;
}

static int userTrapSelectors(ULONG cs, ULONG ss, ULONG fs, ULONG flags)
{
    return (USHORT)cs == 0x1b && (USHORT)ss == 0x23 && (USHORT)fs == 0x3b &&
           !(flags & 0x20000UL);
}

#ifdef _MSC_VER
static const WH_USER_FRAME_LAYOUT *qualifiedUserFrame(VOID)
{
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    PIMAGE_NT_HEADERS nt = kernel ? WhImageHeaders(kernel->Base) : NULL;
    if (!nt) return NULL;
    return userFrameLayout(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum,
                           nt->OptionalHeader.SizeOfImage, kernel->Base);
}

static BOOLEAN readNtPcrStack(ULONG_PTR frame, ULONG_PTR *low, ULONG_PTR *high)
{
    ULONG_PTR bottom, top;
    /* The four images' stack-switch paths publish these bounds in the
     * active KPCR's NT_TIB. NT 4.0 IoGetStackLimits reads the same slots. */
    __asm {
        mov eax, fs:[8]
        mov bottom, eax
        mov eax, fs:[4]
        mov top, eax
    }
    if (!WkXpFrameFits(frame, bottom, top) || top - bottom > 0x10000) return FALSE;
    *low = bottom;
    *high = top;
    return TRUE;
}

static ULONG_PTR threadTib(VOID)
{
    /* x86 SGDT stores a six-byte pseudo-descriptor. Capture both parts
     * of the current CPU's TEB descriptor without migrating mid-read. */
    UCHAR gdtr[6];
    ULONG lo, hi;
    ULONG limit;

    __asm {
        pushfd
        cli
        sgdt gdtr
        lea eax, gdtr
        movzx ecx, word ptr [eax]
        mov edx, [eax+2]
        mov limit, ecx
        xor eax, eax
        cmp ecx, 03fh
        jb captured
        mov eax, [edx+038h]
        mov edx, [edx+03ch]
    captured:
        mov lo, eax
        mov hi, edx
        popfd
    }
    if (limit < 0x3f || (hi & 0xfc00) != 0xf000) return 0;
    limit = (lo & 0xffff) | (hi & 0xf0000);
    if (hi & 0x800000) limit = (limit << 12) | 0xfff;
    if (limit < sizeof(NT_TIB) - 1) return 0;
    return (lo >> 16) | ((hi & 0xff) << 16) | (hi & 0xff000000);
}

static ULONG walkNtUserFrames(const WH_USER_FRAME_LAYOUT *layout, ULONG_PTR active,
    ULONG_PTR split, PVOID *callers, ULONG count)
{
    PUCHAR thread = currentThread();
    ULONG_PTR trap, top, tibAddress;
    const NT_TIB *tib;
    ULONG_PTR low, high, bp, sp;

    if (!thread || !layout || thread[layout->Attached] || thread[layout->Previous] != UserMode)
        return 0;
    top = *(PULONG_PTR)(thread + layout->Initial);
    if (layout->Trap) {
        trap = *(PULONG_PTR)(thread + layout->Trap);
    } else {
        ULONG_PTR tss, entryTop;
        __asm {
            mov eax, fs:[40h]
            mov tss, eax
        }
        entryTop = *(PULONG_PTR)(tss + 4);
        if (top < 0x80 || entryTop != top - 0x80) return 0;
        trap = entryTop - 0x7c;
    }
    if (!userTrapFits(trap, top, active) ||
        !userTrapSelectors(*(PULONG)(trap + 0x6c), *(PULONG)(trap + 0x78),
                           *(PULONG)(trap + 0x50), *(PULONG)(trap + 0x70)))
        return 0;
    bp = *(PULONG)(trap + 0x60);
    sp = *(PULONG)(trap + 0x74);
    tibAddress = threadTib();
    if (!tibAddress || tibAddress >= split || split - tibAddress < sizeof(*tib)) return 0;
    tib = (const NT_TIB *)tibAddress;
    if (tib->Self != tib) return 0;
    low = (ULONG_PTR)tib->StackLimit;
    high = (ULONG_PTR)tib->StackBase;
    if (!WkXpUserStackAllowed(sp, bp, low, high, split)) return 0;
    return WkXpWalkFrames(bp, low, high, split, 1, callers, count, WkXpReadFrame, NULL);
}
#endif
#endif
