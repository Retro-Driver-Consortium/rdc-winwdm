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
%ifdef WK_N51_VXD
extern _WkN51ProbeTrace, _WkN51ProbeControl, _WkN51ProbeObserve
extern _WkN51LoaderObserve, _WkN51ObserveDevLoader
extern _WkN51ProbeComplete
%endif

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

; Device_Init runs the table list. Init_Complete reports WKN51's probe
; results. Kernel32_Initialized deletes the WDM build's mark
; (0042, section 4.5). The VxD stays loaded whatever the list's answer is
; (0039, section 3.5, "Rollback").
control:
%ifdef WK_N51_VXD
    ; Report the incoming message before dispatch or any VMM service call.
    pushfd
    pushad
    cld
    push dword probe_control_count
    push eax
    call _WkN51ProbeTrace
    add esp, 8
    popad
    popfd
%endif
    cld
%ifdef WK_N51_VXD
    cmp eax, 0                    ; Sys_Critical_Init (Windows 98 DDK VMM.INC)
    je .probe
    cmp eax, 2                    ; Init_Complete
    je .probe
%endif
    cmp eax, 1                    ; Device_Init
    jne .kernel32
    pushad
    cld
%ifdef WK_N51_VXD
    ; Read the gates and finish the early publication window.
    push eax
    call _WkN51ProbeControl
    add esp, 4
%endif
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
%ifdef WK_N51_VXD
.probe:
    pushad
    push eax
    call _WkN51ProbeControl
    add esp, 4
    popad
    jmp .done
%endif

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
; Windows 98 SE DDK CONFIGMG.INC and CONFIGMG.H (record 0080).
WKW120_VXDCALL _WkN51LocateDevNode, 00330002h, 3
WKW120_VXDCALL _WkN51GetParent, 00330003h, 3
WKW120_VXDCALL _WkN51GetChild, 00330004h, 3
WKW120_VXDCALL _WkN51GetSibling, 00330005h, 3
WKW120_VXDCALL _WkN51GetDevNodeStatus, 00330036h, 4
WKW120_VXDCALL _WkN51ReadRegistryValue, 0033003Eh, 7

; Windows 98 DDK VPOWERD.INC and Me DDK vpowerd.h.
WKW120_VXDCALL _WkN51RegisterPower, 0026000Ah, 2 ; _VPOWERD_Register_Power_Handler
WKW120_VXDCALL _WkN51GetPowerStatus, 0026000Ch, 1 ; _VPOWERD_W32_Get_System_Power_Status

; Windows 98 DDK VMM.INC, VMM service table and BeginProc HOOK_PROC.
WKW120_VXDCALL _WkN51ProbeCopyPageTable, 00010061h, 4

global _WkN51ProbeGetDdb, _WkN51ProbeInitState
global _WkN51ProbeHook, _WkN51ProbeUnhook
global _WkN51ProbeMask, _WkN51ProbeRestore

_WkN51ProbeGetDdb:
    push edi
    mov eax, [esp+8]              ; device id in AX, no name needed
    xor edi, edi
    int 20h
    dd 00010146h                  ; Get_DDB, ECX is DDB or zero
    mov eax, ecx
    pop edi
    ret

_WkN51ProbeInitState:
    int 20h
    dd 00010111h                  ; VMM_GetSystemInitState, EAX is SYSSTATE_*
    ret

_WkN51ProbeHook:
    push esi
    mov eax, 0027000Ch
    mov esi, probe_hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    setnc al
    movzx eax, al
    pop esi
    ret

_WkN51ProbeUnhook:
    push esi
    mov eax, 0027000Ch
    mov esi, probe_hook
    int 20h
    dd 0001011Ch                  ; Unhook_Device_Service
    setnc al
    movzx eax, al
    pop esi
    ret

align 4
; VMM.INC BeginProc HOOK_PROC places the eight-byte header before
; the entry passed in ESI. VMM fills the slot named by its second jump.
    jmp short probe_hook
probe_chain:
    jmp dword [probe_previous]
probe_hook:
    pushfd
    pushad
    cld
    lea ecx, [esp+36]             ; original return address and nine arguments
    push ecx
    call _WkN51ProbeObserve
    add esp, 4
    popad
    popfd
    ; VXDLDR.H declares nine cdecl arguments. Leave the caller's frame
    ; intact and pass a copy to the previous hook with its entry flags.
%rep 9
    push dword [esp+36]
%endrep
    call probe_chain
    lea esp, [esp+36]
    pushfd
    pushad
    cld
    lea ecx, [esp+36]             ; original frame identifies this snapshot
    push eax                     ; previous service's PELDR status
    push ecx
    call _WkN51ProbeComplete
    add esp, 8
    popad
    popfd
    ret

; CONFIGMG.H: _CONFIGMG_Register_DevLoader(PVMMDDB, ULONG).
%macro WKN51_DEVLOADER_HOOK_CONTROL 2
global %1
%1:
    push esi
    mov eax, 00330032h
    mov esi, devloader_hook
    int 20h
    dd %2
    setnc al
    movzx eax, al
    pop esi
    ret
%endmacro

WKN51_DEVLOADER_HOOK_CONTROL _WkN51HookDevLoader, 00010090h
WKN51_DEVLOADER_HOOK_CONTROL _WkN51UnhookDevLoader, 0001011Ch

align 4
    jmp short devloader_hook
devloader_chain:
    jmp dword [devloader_previous]
devloader_hook:
    pushfd
    pushad
    cld
    lea ecx, [esp+36]
    push ecx
    call _WkN51ObserveDevLoader
    add esp, 4
    popad
    popfd
    jmp devloader_chain

align 4, db 0
devloader_previous: dd 0

; VXDLDR.H: these C services leave their arguments on the stack. Copy
; the arguments for the call through the chain so the original return
; address stays in place, including during nested calls to these hooks.
%macro WKN51_LOADER_HOOK 3
global %1
%1:
    push esi
    mov eax, 00270000h | %2
    mov esi, %%hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    setnc al
    movzx eax, al
    pop esi
    ret

align 4
    jmp short %%hook
%%chain:
    jmp dword [%%previous]
%%hook:
    pushfd
%rep %3
    push dword [esp + 4 * (%3 + 1)]
%endrep
    push dword [esp + 4 * %3]
    popfd
    call %%chain
    pushfd
    pushad
    cld
    lea ecx, [esp + 36 + 4 * (%3 + 1)]
    push ecx                      ; original return address and arguments
    push eax                      ; loader result
    push dword %2
    call _WkN51LoaderObserve
    add esp, 12
    popad
    popfd
    lea esp, [esp + 4 * (%3 + 1)] ; discard copy without changing flags
    ret

align 4, db 0
%%previous: dd 0
%endmacro

WKN51_LOADER_HOOK _WkN51HookLoadModule,   07h, 3
WKN51_LOADER_HOOK _WkN51HookLoadModuleEx, 11h, 4
WKN51_LOADER_HOOK _WkN51HookLoadModule2,  12h, 8
WKN51_LOADER_HOOK _WkN51HookGetProc,      0Bh, 3

_WkN51ProbeMask:
    pushfd
    cli
    pop eax
    ret

_WkN51ProbeRestore:
    push dword [esp+4]
    popfd
    ret

; Keep these words in the resident code object. VMM can reject a separate
; non-executable LE object before calling the control entry.
align 4, db 0
probe_previous: dd 0
probe_control_count: dd 0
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
