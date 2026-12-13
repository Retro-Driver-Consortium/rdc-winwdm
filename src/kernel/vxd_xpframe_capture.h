/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_VXD_XP_FRAME_CAPTURE_H
#define WK_VXD_XP_FRAME_CAPTURE_H

/* Windows 98 DDK VMM.H: tcb_s and Client_Reg_Struc. Only the published
 * prefix and the ring-3 register fields needed to qualify a Win32 stack
 * are used. The active gateway owns the VMM thread and address space. */
typedef struct {
    ULONG Flags, Reserved[2], Signature;
    ULONG_PTR Client;
    ULONG Vm;
} WK_FRAME_TCB;

typedef struct {
    ULONG Di, Si, Bp, Reserved[6], Ip;
    ULONG Cs, Flags, Sp, Ss, Es, Ds, Fs, Gs;
} WK_FRAME_CLIENT;

typedef struct {
    const WK_ENTRY_STACK *Entry;
    const WK_FRAME_TCB *Thread;
    const WK_FRAME_CLIENT *Client;
    ULONG_PTR Process;
    ULONG Vm, Fs, Bp, Sp, Cs, Ss;
    ULONGLONG Descriptor;
} WK_VMM_FRAME_CAPTURE;

ULONG WK_CDECL WkVmmSelectorMapFlat(ULONG vm, ULONG selector, ULONG flags);
ULONGLONG WK_CDECL WkVmmGetDescriptor(ULONG selector, ULONG vm, ULONG flags);

static int sameUserFrame(const WK_VMM_FRAME_CAPTURE *capture)
{
    const WK_ENTRY_STACK *entry = identityEntry();
    const WK_FRAME_CLIENT *client = capture->Client;
    if (!entry || entry != capture->Entry || entry->Id != (ULONG_PTR)capture->Thread ||
        !entry->Attached || entry->Attached != entry->Creator ||
        entry->Attached->Native != capture->Process ||
        capture->Thread->Vm != capture->Vm || capture->Thread->Client != (ULONG_PTR)client)
        return 0;
    return !(client->Flags & 0x20000UL) &&
           client->Bp == capture->Bp && client->Sp == capture->Sp &&
           (USHORT)client->Cs == capture->Cs && (USHORT)client->Ss == capture->Ss &&
           (USHORT)client->Fs == capture->Fs &&
           !((WkVmmGetDescriptor(capture->Fs, capture->Vm, 0) ^ capture->Descriptor) &
             ~((ULONGLONG)0x100 << 32));
}

#endif
