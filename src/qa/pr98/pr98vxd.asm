; PR98.VXD, the trace-only probe VxD of reading R1 (design record 0113,
; section 7): its descriptor block, control procedure and service thunks.
; Test code only. It runs just after WKW120 (16210000h, design record 0039,
; section 3.5) so that a WDM 1.20 supplement, when present, has already
; published its names.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

global _Pr98Descriptor
extern _Pr98State
extern _Pr98Control

; VxD_Desc_Block (Windows 98 DDK VMM.H), SDK 3.0 form (38h bytes), padded to
; 50h, then the tag and the state pointer the WDM probes read (pr98.h).
_Pr98Descriptor:
    dd 0                          ; DDB_Next
    dw 0300h, 0                   ; DDB_SDK_Version, DDB_Req_Device_Number
    db 0, 0                       ; versions
    dw 0                          ; DDB_Flags
    db 'PR98    '
    dd 16210010h, control, 0, 0   ; DDB_Init_Order, control, V86 and PM entries
    dd 0, 0, 0, 0, 0
    times 50h - 38h db 0
    dd 38395250h                  ; 'PR98'
    dd _Pr98State

; Every message goes to C with the message number; the C side answers the
; three it reads and returns 0 for the rest. Carry clear: success.
control:
    pushad
    cld
    push eax
    call _Pr98Control
    add esp, 4
    popad
    clc
    ret

; A cdecl service of N stack arguments, as VXDCALL in VXDWRAPS.H.
%macro PR98_VXDCALL 3
global %1
%1:
    push ebp
    mov ebp, esp
    %assign i %3
    %rep %3
    push dword [ebp + 4 + 4*i]
    %assign i i-1
    %endrep
    int 20h
    dd %2
    lea esp, [esp + 4*%3]
    pop ebp
    ret
%endmacro

PR98_VXDCALL _Pr98LoadModuleEx, 00270011h, 4     ; _PELDR_LoadModuleEx (VXDLDR.H)
PR98_VXDCALL _Pr98LoadModule, 00270007h, 3       ; _PELDR_LoadModule
PR98_VXDCALL _Pr98GetModuleHandle, 00270008h, 1  ; _PELDR_GetModuleHandle
PR98_VXDCALL _Pr98FreeModule, 0027000Eh, 2       ; _PELDR_FreeModule
PR98_VXDCALL _Pr98GetProcAddress, 0027000Bh, 3   ; _PELDR_GetProcAddress
PR98_VXDCALL _Pr98AddExportTable, 0027000Ch, 9   ; _PELDR_AddExportTable
PR98_VXDCALL _Pr98LocateDevNode, 00330002h, 3    ; CONFIGMG.H service 2
PR98_VXDCALL _Pr98SetupDevNode, 00330034h, 2     ; CONFIGMG.H service 34h
PR98_VXDCALL _Pr98GetDevNodeStatus, 00330036h, 4 ; CONFIGMG.H service 36h

; Get_System_Time (VMM.H service 3Fh): milliseconds since Windows started.
global _Pr98Now
_Pr98Now:
    int 20h
    dd 0001003Fh
    ret

; Pr98ReadFile(path, buffer, size): the bytes read, or -1. IFSMgr's ring-0
; file service (IFSMGR.INC: IFSMgr_Ring0_FileIO, service 32h of device 40h;
; R0_OPENCREATFILE D500h, R0_READFILE D600h, R0_CLOSEFILE D700h), so that the
; stub probe can have its image read at Device_Init instead of reading it with
; ZwCreateFile from a DriverEntry.
global _Pr98ReadFile
_Pr98ReadFile:
    push ebx
    push esi
    push edi
    mov esi, [esp + 16]
    mov eax, 0D500h
    mov ebx, 40h                  ; read only, deny none
    xor ecx, ecx
    mov edx, 1                    ; open an existing file
    int 20h
    dd 00400032h
    jc .fail
    mov ebx, eax
    mov eax, 0D600h
    mov ecx, [esp + 24]
    xor edx, edx
    mov esi, [esp + 20]
    int 20h
    dd 00400032h
    pushfd
    push eax
    mov eax, 0D700h
    int 20h
    dd 00400032h
    pop eax
    popfd
    jc .fail
    pop edi
    pop esi
    pop ebx
    ret
.fail:
    mov eax, -1
    pop edi
    pop esi
    pop ebx
    ret
