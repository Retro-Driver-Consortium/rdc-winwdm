; Static descriptor, control entry and VXDLDR (device 27h) and VMM
; thunks for the WDM 1.20 and NDIS 5.1 supplements. Code and data stay resident.
;
; WKW120 runs at 16210000h, after NTKERN's export tables and before CONFIGMG
; first loads WDM drivers (design record 0039, section 3.5). WKN51 runs at
; 54002001h, after NDIS.VXD publishes its table (0044, section 3.3.1).
; Neither VxD has its own FS or structured-exception chain. The thunks call
; int 20h directly, without the switch of vxd_seh.inc.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

global _WkW120Descriptor
extern _WkW120VxdDeviceInit
extern _WkW120VxdKernel32

; The VxD_Desc_Block (Windows 98 DDK VMM.H) uses the build's name and
; order, no device number and only the control procedure.
_WkW120Descriptor:
    dd 0                          ; DDB_Next
    dw 0300h, 0                   ; DDB_SDK_Version, DDB_Req_Device_Number
    db 0, 0                       ; DDB_Dev_Major_Version, DDB_Dev_Minor_Version
    dw 0                          ; DDB_Flags
%ifdef WK_N51_VXD
    db 'WKN51   '
    dd 54002001h, control, 0, 0   ; after NDIS.VXD (record 0044, section 3.3.1)
%else
    db 'WKW120  '
    dd 16210000h, control, 0, 0   ; DDB_Init_Order, control, V86 and PM entries
%endif
    dd 0, 0, 0, 0, 0              ; the reference data and service tables

; The control procedure: Device_Init runs the table list, Kernel32_Initialized
; deletes the WDM build's mark (0042, section 4.5). Other messages do nothing,
; and the VxD stays loaded whatever the list's answer is (0039, section 3.5,
; "Rollback").
control:
    cld
    cmp eax, 1                    ; Device_Init
    jne .kernel32
    pushad
    cld
    call _WkW120VxdDeviceInit
    popad
    jmp .done
.kernel32:
    cmp eax, 31h                  ; Kernel32_Initialized
    jne .done
    pushad
    cld
    call _WkW120VxdKernel32
    popad
.done:
    clc
    ret

; A cdecl service of N stack arguments, called from C, as VXDCALL in
; vxd_seh.inc is but without its switch of FS: the arguments are copied so
; that the service finds them where a C caller puts them.
%macro WKW120_VXDCALL 3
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

; ------------------------------------------------------------ VXDLDR
WKW120_VXDCALL _WkW120PeldrLoadModuleEx, 00270011h, 4    ; _PELDR_LoadModuleEx(module, name, list, flags): VXDLDR.H, service 11h
WKW120_VXDCALL _WkW120PeldrLoadModule, 00270007h, 3      ; _PELDR_LoadModule(module, name, list)
%ifndef WK_N51_VXD
WKW120_VXDCALL _WkW120PeldrGetModuleHandle, 00270008h, 1 ; _PELDR_GetModuleHandle(name)
%endif
WKW120_VXDCALL _WkW120PeldrFreeModule, 0027000Eh, 2      ; _PELDR_FreeModule(module, list)
%ifndef WK_N51_VXD
WKW120_VXDCALL _WkW120PeldrGetEntryPoint, 0027000Ah, 1   ; _PELDR_GetEntryPoint(module)
%endif
WKW120_VXDCALL _WkW120PeldrGetProcAddress, 0027000Bh, 3  ; _PELDR_GetProcAddress(module, name, list)
WKW120_VXDCALL _WkW120PeldrAddExportTable, 0027000Ch, 9  ; _PELDR_AddExportTable
WKW120_VXDCALL _WkW120PeldrRemoveExportTable, 0027000Dh, 2 ; _PELDR_RemoveExportTable(table, list)

%ifdef WK_N51_VXD
; Windows 98 DDK VPOWERD.INC and Me DDK vpowerd.h.
WKW120_VXDCALL _WkN51RegisterPower, 0026000Ah, 2 ; _VPOWERD_Register_Power_Handler
WKW120_VXDCALL _WkN51GetPowerStatus, 0026000Ch, 1 ; _VPOWERD_W32_Get_System_Power_Status

; Find one exact file and close its context. Windows 98 DDK IFS.H and
; HELP_OTHER.CHM, IFSMgr_Ring0_FileIO: path in ESI, find data in EDX,
; attribute mask in CX, and the returned handle in EAX.
global _WkN51FindFile
_WkN51FindFile:
    push esi
    push ebx
    mov esi, [esp+12]
    mov edx, [esp+16]
    xor ecx, ecx
    mov eax, 4E00h                      ; R0_FINDFIRSTFILE
    int 20h
    dd 00400032h                       ; IFSMgr_Ring0_FileIO
    jc .result
    mov ebx, eax
    mov eax, 0DC00h                     ; R0_FINDCLOSEFILE
    int 20h
    dd 00400032h
.result:
    setnc al
    movzx eax, al
    pop ebx
    pop esi
    ret
%endif

; ------------------------------------------------------------ VMM
WKW120_VXDCALL _WkW120HeapAllocate, 0001004Fh, 2    ; _HeapAllocate(bytes, flags)
WKW120_VXDCALL _WkW120HeapFree, 00010051h, 2        ; _HeapFree(address, flags)
WKW120_VXDCALL _WkW120RegOpenKey, 00010148h, 3      ; _RegOpenKey(key, subkey, &result)
WKW120_VXDCALL _WkW120RegCloseKey, 00010149h, 1     ; _RegCloseKey(key)
WKW120_VXDCALL _WkW120RegDeleteValue, 0001014Fh, 2  ; _RegDeleteValue(key, name)
WKW120_VXDCALL _WkW120RegQueryValueEx, 00010151h, 6 ; _RegQueryValueEx(key, name, reserved, &type, &data, &size)
WKW120_VXDCALL _WkW120RegSetValueEx, 00010152h, 6   ; _RegSetValueEx(key, name, reserved, type, &data, size)
WKW120_VXDCALL _WkW120RegFlushKey, 00010155h, 1     ; _RegFlushKey(key)

; WkW120ConfigDirectory(void): the Windows folder, no trailing backslash, in
; EAX (Get_Config_Directory answers in EDX; VMM.H).
global _WkW120ConfigDirectory
_WkW120ConfigDirectory:
    int 20h
    dd 000100B7h
    mov eax, edx
    ret

; WkW120Debug(const char *s): the NUL-terminated text to the debug port E9h,
; QEMU's isa-debugcon, as vxd.asm's debug_out writes.
global _WkW120Debug
_WkW120Debug:
    push esi
    mov esi, [esp+8]
    cld
.next:
    lodsb
    test al, al
    jz .done
    out 0e9h, al
    jmp .next
.done:
    pop esi
    ret
