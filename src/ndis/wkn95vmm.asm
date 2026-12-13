; WKNDIS95.SYS's calls of the VMM and CONFIGMG on Windows 95 (design record
; 0030, sections 3.5 and 3.8; questions 268 and 520): Windows 95's NDIS.VXD
; gives an image of the NT format NDIS.SYS's names only, so the rest is
; reached as a VxD reaches it, by int 20h and the service's dword, which
; the VMM's dynamic link turns into a call or, with the jump bit (8000h), a
; jump. Service numbers as kernel/vxd_plat.asm gives them (the Windows 98
; SE DDK's tables with WIN40SERVICES; CONFIGMG's of version 4.0).
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

; The cdecl CONFIGMG services: a VxDJmp, so that the C caller's return
; address and arguments are the service's (kernel/vxd_plat.asm).
%macro VXDJMP 2
global %1
%1:
    int 20h
    dd %2 | 8000h
%endmacro

VXDJMP _Wkn95CmLocate,    00330002h  ; _CONFIGMG_Locate_DevNode
VXDJMP _Wkn95CmParent,    00330003h  ; _CONFIGMG_Get_Parent
VXDJMP _Wkn95CmChild,     00330004h  ; _CONFIGMG_Get_Child
VXDJMP _Wkn95CmSibling,   00330005h  ; _CONFIGMG_Get_Sibling
VXDJMP _Wkn95CmDeviceId,  00330007h  ; _CONFIGMG_Get_Device_ID

global _Wkn95VmmVersion, _Wkn95GetDdb, _Wkn95Lock, _Wkn95Unlock

; Wkn95VmmVersion(void): AH.AL, the VMM's version (service 0).
_Wkn95VmmVersion:
    int 20h
    dd 00010000h                    ; Get_VMM_Version
    movzx eax, ax
    ret

; Wkn95GetDdb(name): the DDB of the VxD of that eight-character name, or 0.
; A VMM 4.0 service: the caller checks the version first.
_Wkn95GetDdb:
    push edi
    xor eax, eax                    ; device id 0: look up by name
    mov edi, [esp+8]
    xor ecx, ecx
    int 20h
    dd 00010146h                    ; Get_DDB: ECX = DDB or 0
    mov eax, ecx
    jnc .done
    xor eax, eax
.done:
    pop edi
    ret

%ifdef W95_NDIS_INTERRUPT
; Drivers never define W95_NDIS_INTERRUPT (record 0091).
; OSR2's registration failure at 4:C7F1 returns with IF clear
; (record 0091). Preserve flags across the native stdcall.
extern _NdisMRegisterInterrupt@28
global _Wkn95RegisterInterrupt@28
_Wkn95RegisterInterrupt@28:
    pushfd
%rep 7
    push dword [esp+32]
%endrep
    call _NdisMRegisterInterrupt@28
    popfd
    ret 28
%endif

; Wkn95Lock(void): the flags, then interrupts off (one processor).
_Wkn95Lock:
    pushfd
    pop eax
    cli
    ret

; Wkn95Unlock(flags): interrupts on again if they were.
_Wkn95Unlock:
    test dword [esp+4], 200h
    jz .off
    sti
.off:
    ret
