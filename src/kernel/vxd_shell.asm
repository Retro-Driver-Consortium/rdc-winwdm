; The SHELL VxD's system broadcasts, which carry Windows 95's hardware profile
; changes (design record 0185, section 4.3). Only vxd_pnp.c's hookProfiles
; calls these, once the platform is known to be Windows 95 and its SHELL to
; have the two broadcast services, which Windows 3.x's has not.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
%include "kernel/vxd_seh.inc"
section .text align=4

VXDCALL _WkShellGetVersion, 00170000h, 0            ; SHELL_Get_Version: EAX
VXDCALL _WkShellHookBroadcast, 00170011h, 3         ; _SHELL_HookSystemBroadcast(callback, reference, order)
VXDCALL _WkShellUnhookBroadcast, 00170012h, 1       ; _SHELL_UnhookSystemBroadcast(handle)

; The hook's callback, cdecl (uMsg, wParam, lParam, reference): an entry of
; the VMM's, so the switch of FS goes round the C routine as for CONFIGMG's
; handlers (vxd_plat.asm, CMTHUNK).
global _WkSehBroadcastThunk
extern _WkPnpBroadcast
_WkSehBroadcastThunk:
    SEH_ENTER
    %rep 4
    push dword [esp+12+4*4]         ; the last argument first: each push moves the next to the same place
    %endrep
    call _WkPnpBroadcast
    add esp, 4*4
    FPLEAVE
    SEH_LEAVE
    ret
