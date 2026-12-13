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

; Private Directed_Sys_Control message (Windows 98 DDK VMM.H). EBX is
; WKN51's thunk. EDX points to a zeroed slot for WKW120's selector.
%define WKW120_N51_CONFIG 70005751h

; Match the WKN51 C control's production and host test configurations.
%ifndef WK_N51_VXD
    %define WKW120_IOCTL
%elifdef WK_N51_DIAG_TEST
    %define WKW120_IOCTL
%elifndef WK_N51_VXD_TEST
    %define WKW120_IOCTL
%endif

global _WkW120Descriptor
extern _WkW120VxdDeviceInit
extern _WkW120VxdKernel32
extern _WkW120VxdInitComplete
%ifndef WK_N51_VXD
extern _WkW600DestroyThread, _WkW120ThreadControl
%ifdef WK_W120_THREAD_TRACE
extern _WkW120ThreadTrace
%endif
extern _WkW120ImageFreeHook, _WkW120LoadHook
extern _WkW120EntryAsked, _WkW120EntryCompleted
extern _WkW120KmdfExit
%endif
%ifdef WK_N51_VXD
extern _WkN51ProbeTrace, _WkN51ProbeControl, _WkN51ProbeObserve
extern _WkN51LoaderObserve, _WkN51ObserveDevLoader, _WkN51ObserveRegisterDriver, _WkN51RegisterDriverDone
extern _WkN51GetHandlerDone
extern _WkN51ProbeComplete
%ifdef WKW120_IOCTL
extern _WkN51VxdControl
%endif
%else
extern _WkW120SehInstall, _WkW120SehEnter, _WkW120SehLeave
extern _WkW120SehSelect, _WkW120SehOriginal, _WkW120SehTargets
extern _WkW120SehInstallHandler
extern _WkW120LogInit, _WkW120VxdSystemExit, _WkW120LogSaveEvent, _WkW120VxdControl, _WkLogWrite@4
%endif

; The VxD_Desc_Block (Windows 98 DDK VMM.H) uses the build's name and
; order, no device number and only the control procedure.
_WkW120Descriptor:
    dd 0                          ; DDB_Next
    dw 0300h, 0                   ; DDB_SDK_Version, DDB_Req_Device_Number
    db 0, 0                       ; DDB_Dev_Major_Version, DDB_Dev_Minor_Version
    dw 0                          ; DDB_Flags: static, no Win32 service table
%ifdef WK_N51_VXD
    db 'WKN51   '
    dd 54002001h, control, 0, 0   ; after NDIS.VXD (record 0044, section 3.3.1)
%else
    db 'WKW120  '
    dd 16210000h, control, 0, 0   ; DDB_Init_Order, control, V86 and PM entries
%endif
    dd 0, 0, 0, 0, 0              ; the reference data and service tables

; Device_Init runs the table list. Init_Complete reports WKN51's probe
; results and retries either VxD's power registration. Kernel32_Initialized
; deletes the WDM build's mark
; (0042, section 4.5). The VxD stays loaded whatever the list's answer is
; (0039, section 3.5, "Rollback"). WKW120 reports KMDF residency at
; System_Exit. Both shutdown messages reach its log handler.
; WKN51 has neither shutdown handler.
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
%ifndef WK_N51_VXD
    pushfd
%ifdef WK_W120_THREAD_TRACE
    cmp eax, 1dh                  ; CREATE_THREAD through DESTROY_THREAD (VMM.INC)
    jb .no_thread_trace
    cmp eax, 21h
    ja .no_thread_trace
    pushad
    cld
    push dword [esp + 32]         ; flags saved before testing the message
    push edi
    push eax
    call _WkW120ThreadTrace
    add esp, 12
    popad
.no_thread_trace:
%endif
    cmp eax, 20h                  ; THREAD_Not_Executeable, subject handle in EDI
    je .thread_control
    cmp eax, 21h                  ; DESTROY_THREAD
    je .thread_control
    popfd
.normal_control:
%endif
    cld
%ifdef WK_N51_VXD
    cmp eax, 0                    ; Sys_Critical_Init (Windows 98 DDK VMM.INC)
    je .probe
    cmp eax, 2                    ; Init_Complete
    je .probe
%else
    cmp eax, 0                    ; Sys_Critical_Init (VMM.INC)
    je .log_init
    cmp eax, 5                    ; System_Exit
    je .system_exit
    cmp eax, 17h                  ; Device_Reboot_Notify (VMM.INC, record 0093, section 4)
    je .system_exit
    cmp eax, 23h                  ; W32_DEVICEIOCONTROL
    je .ioctl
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
%else
    call _WkW120SehInstall
%endif
    call _WkW120VxdDeviceInit
%ifndef WK_N51_VXD
    call _WkW120SehInstallHandler
%endif
    popad
    jmp .done
.kernel32:
%ifndef WK_N51_VXD
    cmp eax, WKW120_N51_CONFIG
    jne .destroy_thread
    test ebx, ebx
    jz .done
    test edx, edx
    jz .done
    cmp byte [seh_driver_hooked], 0
    je .done
    mov [seh_route_thunk], ebx
    mov dword [edx], _WkW120SehSelect
    jmp .done
.destroy_thread:
    cmp eax, 21h                  ; DESTROY_THREAD without a thread sidecar
    jne .check_kernel32
    pushad
    push edi
    call _WkW600DestroyThread
    add esp, 4
    popad
    jmp .done
.check_kernel32:
    cmp eax, 2                    ; INIT_COMPLETE: all devices initialized (VMM.H)
    jne .kernel32_message
    pushfd
    pushad
    call _WkW120VxdInitComplete
    popad
    popfd
    jmp .done
.kernel32_message:
%endif
%ifdef WKW120_IOCTL
%ifdef WK_N51_VXD
    cmp eax, 23h                  ; W32_DEVICEIOCONTROL (Windows 98 DDK VMM.H)
    je .ioctl
%endif
%endif
    cmp eax, 31h                  ; Kernel32_Initialized
    jne .done
    pushad
    cld
    call _WkW120VxdKernel32
    popad
.done:
    clc
    ret
%ifndef WK_N51_VXD
.thread_control:
    pushad
    cld
    push edi
    push eax
    call _WkW120ThreadControl
    add esp, 8
    test eax, eax
    jz .thread_absent
    cmp dword [esp + 28], 21h     ; saved EAX
    jne .thread_done
    push edi
    call _WkW600DestroyThread
    add esp, 4
.thread_done:
    popad
    popfd
    jmp .done
.thread_absent:
    popad
    popfd
    jmp .normal_control
%endif
%ifdef WK_N51_VXD
.probe:
    pushad
    push eax
    call _WkN51ProbeControl
    add esp, 4
    popad
    cmp eax, 2                    ; Init_Complete: the power registration retry
    jne .done
    pushad
    call _WkW120VxdInitComplete
    popad
    jmp .done
%else
.log_init:
    pushad
    call _WkW120LogInit
    popad
    jmp .done
.system_exit:
    pushad
    cmp eax, 5                    ; System_Exit
    jne .save_exit_log
    ; Record KMDF residency before requesting the log save.
    call _WkW120KmdfExit
.save_exit_log:
    call _WkW120VxdSystemExit
    popad
    jmp .done
%endif
%ifdef WKW120_IOCTL
.ioctl:
    pushad
    push esi                      ; Windows 98 DDK VWIN32.H: linear DIOCParams in ESI
%ifdef WK_N51_VXD
    call _WkN51VxdControl
%else
    call _WkW120VxdControl
%endif
    add esp, 4
    mov [esp+28], eax             ; Win32 status through the saved EAX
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

%ifndef WK_N51_VXD
WKW120_VXDCALL _WkW120CopyPageTable, 00010061h, 4 ; Windows 98 DDK VMM.INC
WKW120_VXDCALL _WkW120PageReserve, 0001011Dh, 3
WKW120_VXDCALL _WkW120PageCommit, 0001011Eh, 5
WKW120_VXDCALL _WkW120AllocatePages, 00010053h, 8
WKW120_VXDCALL _WkW120PageFree, 00010055h, 2
WKW120_VXDCALL _WkW120PageCommitPhys, 00010128h, 4
WKW120_VXDCALL _WkW120PageDecommit, 0001011Fh, 3
; _WkW120LinPageLock and _WkW120LinPageUnLock are defined with the
; private KS user mapper's services below.
WKW120_VXDCALL _WkW120PageModifyPermissions, 00010133h, 4
; Intel SDM vol. 3A: CR0.WP makes read-only PTEs bind supervisor writes.
global _WkW120SupervisorWriteProtect
_WkW120SupervisorWriteProtect:
        mov     eax, cr0
        and     eax, 00010000h
        ret
; Windows 98 DDK VMM.H and DEBUG.INC: ZF set when no debugger is installed.
global _WkW120TestDebugInstalled
_WkW120TestDebugInstalled:
    pushad
    int 20h
    dd 000100C1h                  ; Test_Debug_Installed
    setnz al
    movzx eax, al
    mov [esp+28], eax
    popad
    ret
%endif

; ------------------------------------------------------------ VXDLDR
WKW120_VXDCALL _WkW120PeldrLoadModuleEx, 00270011h, 4    ; _PELDR_LoadModuleEx(module, name, list, flags): VXDLDR.H, service 11h
WKW120_VXDCALL _WkW120PeldrLoadModule, 00270007h, 3      ; _PELDR_LoadModule(module, name, list)
WKW120_VXDCALL _WkW120PeldrGetModuleHandle, 00270008h, 1 ; _PELDR_GetModuleHandle(name)
%ifndef WK_N51_VXD
global _WkW120CurrentVm
_WkW120CurrentVm:
    push ebx
    int 20h
    dd 00010001h                  ; Get_Cur_VM_Handle returns EBX
    mov eax, ebx
    pop ebx
    ret
WKW120_VXDCALL _WkW120PeldrGetModuleUsage, 00270009h, 1  ; _PELDR_GetModuleUsage(handle)
%endif
WKW120_VXDCALL _WkW120PeldrFreeModule, 0027000Eh, 2      ; _PELDR_FreeModule(module, list)
%ifndef WK_N51_VXD
WKW120_VXDCALL _WkW120PeldrGetEntryPoint, 0027000Ah, 1   ; _PELDR_GetEntryPoint(module)
%endif
WKW120_VXDCALL _WkW120PeldrGetProcAddress, 0027000Bh, 3  ; _PELDR_GetProcAddress(module, name, list)
WKW120_VXDCALL _WkW120PeldrAddExportTable, 0027000Ch, 9  ; _PELDR_AddExportTable
WKW120_VXDCALL _WkW120PeldrRemoveExportTable, 0027000Dh, 2 ; _PELDR_RemoveExportTable(table, list)

%ifndef WK_N51_VXD
; docs/testing/wdm-98-boot-exceptions.md, sections 2 and 3: the VMM's
; ring-0 entries load the thread selector, but NTKERN's boot entries
; on those systems can inherit the flat data selector from CONFIGMG.
global _WkW120SehControlSlot, _WkW120SehControl
global _WkW120SehThread, _WkW120SehMask, _WkW120SehRestore
global _WkW120SehEnable

_WkW120SehControlSlot:
    pushad
    mov eax, 4Bh                  ; NTKERN, Windows 98 DDK VMM.INC
    xor edi, edi
    int 20h
    dd 00010146h                  ; Get_DDB, ECX is DDB or zero
    jecxz .done
    lea ecx, [ecx+18h]            ; DDB_Control_Proc, VxD_Desc_Block
.done:
    mov [esp+28], ecx
    popad
    ret

_WkW120SehThread:
    pushad
    int 20h
    dd 00010108h                  ; Get_Cur_Thread_Handle, EDI
    mov [esp+28], edi
    popad
    ret

_WkW120SehMask:
    pushfd
    pop eax
    cli
    ret

_WkW120SehRestore:
    push dword [esp+4]
    popfd
    ret

_WkW120SehEnable:
    pushfd
    pop eax
    sti
    ret

; Both wrappers keep a two-dword C scope on the stack. Preserve the
; control procedure's complete register/flags interface around the helpers.
%macro WKW120_SEH_ENTER 0
    push fs
    lea esp, [esp-8]
    pushfd
    pushad
    int 20h
    dd 00010199h                  ; Load_FS_Service, Windows 98 DDK VMM.INC
    cld
    xor eax, eax
    mov ax, fs
    movzx ecx, word [esp+44]      ; saved FS (upper word of push fs is unspecified)
    lea edx, [esp+36]             ; scope
    push eax
    push ecx
    push edx
    call _WkW120SehEnter
    add esp, 12
    popad
    popfd
%endmacro

%macro WKW120_SEH_LEAVE 0
    pushfd
    pushad
    cld
    lea eax, [esp+36]
    push eax
    call _WkW120SehLeave
    add esp, 4
    popad
    popfd
    ; Keep NTKERN's flags while discarding the scope and restoring FS.
    lea esp, [esp+8]
    pop fs
%endmacro

_WkW120SehControl:
    WKW120_SEH_ENTER
    call [_WkW120SehOriginal]
    WKW120_SEH_LEAVE
    ret

; CONFIGMG.H: both registration services take the handler second.
; BeginProc HOOK_PROC in VMM.INC specifies the preceding two jumps.
%macro WKW120_SEH_HOOK 3
global %1
%1:
    pushad
    mov eax, %2
    mov esi, %%hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    setnc al
%if %3
    mov [seh_driver_hooked], al
%endif
    movzx eax, al
    mov [esp+28], eax
    popad
    ret
align 4
    jmp short %%hook
%%chain:
    jmp dword [%%previous]
%%hook:
    pushfd
    pushad
    cld
%if %3
    mov eax, [esp+44]
    cmp eax, [seh_route_thunk]
    je %%selected                 ; WKN51 already used our selector
%endif
    push dword [esp+44]
    call _WkW120SehSelect
    add esp, 4
    mov [esp+44], eax
%%selected:
    popad
    popfd
    jmp %%chain
align 4, db 0
%%previous: dd 0
%endmacro

WKW120_SEH_HOOK _WkW120SehHookDriver, 0033000Eh, 1
WKW120_SEH_HOOK _WkW120SehHookEnumerator, 0033000Fh, 0
align 4, db 0
seh_route_thunk: dd 0
seh_driver_hooked: db 0

; CONFIGMG.H CMCONFIGHANDLER and CMENUMHANDLER are both cdecl with five
; dword arguments. Copy from last to first as ESP moves, leaving the
; original arguments for CONFIGMG to discard.
%assign seh_index 0
%rep 8
_WkW120SehThunk %+ seh_index:
    push dword [_WkW120SehTargets + 4*seh_index]
    jmp seh_callback
%assign seh_index seh_index + 1
%endrep

seh_callback:
    WKW120_SEH_ENTER
%rep 5
    push dword [esp+36]
%endrep
    call [esp+32]
    lea esp, [esp+20]
    WKW120_SEH_LEAVE
    lea esp, [esp+4]
    ret

align 4
global _WkW120SehThunks
_WkW120SehThunks:
%assign seh_index 0
%rep 8
    dd _WkW120SehThunk %+ seh_index
%assign seh_index seh_index + 1
%endrep
%endif

%ifndef WK_N51_VXD
; Windows 98 DDK VMM.INC and VXDWRAPS.H (_WkW120PageFree and
; _WkW120CopyPageTable are defined with the page services above).

; _PageAllocate returns the handle in EAX and the mapping in EDX.
global _WkW120PageAllocate
_WkW120PageAllocate:
    push ebp
    mov ebp, esp
    push dword 0
    lea eax, [ebp-4]             ; physical address scratch
    push dword 4000000Bh         ; PAGEMAPGLOBAL | PAGEFIXED | PAGEUSEALIGN | PAGEZEROINIT
    push eax                     ; physical address output
    push dword [ebp+12]          ; maxPhys (PFN)
    push dword [ebp+8]           ; minPhys (PFN)
    push dword 0                 ; AlignMask
    push dword 0                 ; hvm
    push dword 1                 ; PG_SYS
    push dword 1                 ; one page
    int 20h
    dd 00010053h
    add esp, 32
    mov ecx, [ebp+16]
    mov [ecx], edx
    mov esp, ebp
    pop ebp
    ret

; Windows 98 DDK CONFIGMG.INC and CONFIGMG.H: the bus description tree.
WKW120_VXDCALL _WkW120CmLocate, 00330002h, 3
WKW120_VXDCALL _WkW120CmParent, 00330003h, 3
WKW120_VXDCALL _WkW120CmChild, 00330004h, 3
WKW120_VXDCALL _WkW120CmSibling, 00330005h, 3
WKW120_VXDCALL _WkW120CmId, 00330007h, 4
%endif

%ifdef WK_N51_VXD
; Windows 98 SE DDK CONFIGMG.INC and CONFIGMG.H (record 0080).
WKW120_VXDCALL _WkN51LocateDevNode, 00330002h, 3
WKW120_VXDCALL _WkN51GetParent, 00330003h, 3
WKW120_VXDCALL _WkN51GetChild, 00330004h, 3
WKW120_VXDCALL _WkN51GetSibling, 00330005h, 3
WKW120_VXDCALL _WkN51GetDevNodeStatus, 00330036h, 4
WKW120_VXDCALL _WkN51ReadRegistryValue, 0033003Eh, 7

; Windows 98 DDK NTKERN.H/VXDWRAPS.H: DEVNODE _cdecl
; _NtKernPhysicalDeviceObjectToDevNode(PDEVICE_OBJECT), NTKERN service 9.
WKW120_VXDCALL _WkN51PdoToDevNode, 004B0009h, 1

; Windows 98 DDK VPOWERD.INC and Me DDK vpowerd.h.
WKW120_VXDCALL _WkN51RegisterPower, 0026000Ah, 2 ; _VPOWERD_Register_Power_Handler
WKW120_VXDCALL _WkN51GetPowerStatus, 0026000Ch, 1 ; _VPOWERD_W32_Get_System_Power_Status

; WkN51ProfileString(section, key): Get_Profile_String (98 and Me VMM.H), ESI
; the SYSTEM.INI section, EDI the entry name, EDX the default (none); the
; value in EDX, carry set when there is none. Valid during initialization.
global _WkN51ProfileString
_WkN51ProfileString:
    push esi
    push edi
    mov esi, [esp+12]
    mov edi, [esp+16]
    xor edx, edx
    int 20h
    dd 000100B3h                    ; Get_Profile_String
    mov eax, edx
    jnc .done
    xor eax, eax
.done:
    pop edi
    pop esi
    ret

global _WkN51ProbeInitState
global _WkN51ProbeHook, _WkN51ProbeUnhook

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

; Connect the two hooks while publishing, outside the registration path.
; A WKW120 without this message leaves the selector slot zero.
global _WkN51GetConfigSelector
_WkN51GetConfigSelector:
    pushad
    xor eax, eax
    mov edi, wkw120_name
    int 20h
    dd 00010146h                  ; Get_DDB, by name (Windows 98 DDK VMM.H)
    test ecx, ecx
    jz .done
    push dword 0
    mov edx, esp
    mov ebx, [esp+40]             ; WKN51's thunk
    mov eax, WKW120_N51_CONFIG
    int 20h
    dd 00010147h                  ; Directed_Sys_Control
    pop eax
    mov [esp+28], eax
    jmp .return
.done:
    xor eax, eax
    mov [esp+28], eax
.return:
    popad
    ret
wkw120_name: db 'WKW120  ', 0

; CONFIGMG.H: _CONFIGMG_Register_Device_Driver(DEVNODE, CMCONFIGHANDLER,
; ULONG, ULONG), CONFIGMG service 0Eh. The observer may put its own handler
; in the caller's second argument before CONFIGMG reads it (record 0119,
; section 4.7). The hook stays for the life of the system.
global _WkN51HookRegisterDriver
_WkN51HookRegisterDriver:
    push esi
    mov eax, 0033000Eh
    mov esi, register_hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    setnc al
    movzx eax, al
    pop esi
    ret

align 4
    jmp short register_hook
register_chain:
    jmp dword [register_previous]
register_hook:
    push dword 0                  ; private record, outside the saved registers
    pushfd
    pushad
    cld
    lea ecx, [esp+40]             ; the caller's return address, then the arguments
    push ecx
    call _WkN51ObserveRegisterDriver
    add esp, 4
    mov [esp+36], eax
    test eax, eax
    jz .passthrough
    popad
    popfd
    ; Call on with a copy of the four arguments (the observer may have put
    ; its handler in the second), then report CONFIGMG's answer with this
    ; call's record. LEA moves the stack without changing the flags.
%rep 4
    push dword [esp+20]
%endrep
    call register_chain
    lea esp, [esp+16]
    pushfd
    pushad
    cld
    push dword [esp+36]           ; the record
    push eax                      ; CONFIGMG's answer
    call _WkN51RegisterDriverDone
    add esp, 8
    popad
    popfd
    lea esp, [esp+4]
    ret
.passthrough:
    popad
    popfd
    lea esp, [esp+4]
    jmp register_chain

align 4, db 0
register_previous: dd 0

; CONFIGMG.H: _CONFIGMG_Get_DevNode_Handler(DEVNODE, PFARULONG, ULONG),
; CONFIGMG service 6Fh. NDIS.VXD reads a WDM devnode's handler (NTKERN's)
; with it before it registers its own, and calls what it read from its own;
; the asker is given the handler this VxD's thunk stands for (record 0119,
; section 4.7). The hook stays for the life of the system.
global _WkN51HookGetHandler
_WkN51HookGetHandler:
    push esi
    mov eax, 0033006Fh
    mov esi, handler_hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    setnc al
    movzx eax, al
    pop esi
    ret

align 4
    jmp short handler_hook
handler_chain:
    jmp dword [handler_previous]
handler_hook:
    ; Call on with a copy of the three arguments, then put the answer right
    ; in the caller's own place for it.
%rep 3
    push dword [esp+12]
%endrep
    call handler_chain
    lea esp, [esp+12]
    pushfd
    pushad
    cld
    lea ecx, [esp+40]             ; the caller's arguments
    push ecx
    push eax                      ; CONFIGMG's answer
    call _WkN51GetHandlerDone
    add esp, 8
    popad
    popfd
    ret

align 4, db 0
handler_previous: dd 0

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

; Keep these words in the resident code object. VMM can reject a separate
; non-executable LE object before calling the control entry.
align 4, db 0
probe_previous: dd 0
probe_control_count: dd 0
%endif

; ------------------------------------------------------------ VMM
; Windows 98 DDK VMM.INC: Get_DDB takes AX and EDI and returns ECX.
global _WkN51ProbeGetDdb
global _WkW120GetDdb
_WkN51ProbeGetDdb:
_WkW120GetDdb:
    push edi
    mov eax, [esp+8]              ; device id in AX, no name needed
    xor edi, edi
    int 20h
    dd 00010146h
    mov eax, ecx
    pop edi
    ret

; Windows 98 SE DDK VMM.H, _CopyPageTable(page, count, buffer, flags).
%ifdef WK_N51_VXD
WKW120_VXDCALL _WkN51ProbeCopyPageTable, 00010061h, 4
global _WkN51ProbeMask, _WkN51ProbeRestore
_WkN51ProbeMask:
%else
global _WkW120MaskInterrupts, _WkW120RestoreInterrupts
_WkW120MaskInterrupts:
%endif
    pushfd
    cli
    pop eax
    ret

%ifdef WK_N51_VXD
_WkN51ProbeRestore:
%else
_WkW120RestoreInterrupts:
%endif
    push dword [esp+4]
    popfd
    ret

; WkW120VpowerdService(service): nonzero when VPOWERD's service of that
; number may be called. Windows 98 DDK VMM.H (VxD_Desc_Block) and
; VPOWERD.H. A system set up without power management loads no VPOWERD,
; and APM shares VPOWERD's device ID, so verify the provider, its
; initialization and the service slot: an int 20h link to an absent
; device or service stops the boot (docs/issues/0010).
global _WkW120VpowerdService
_WkW120VpowerdService:
    push edi
    mov eax, 26h                  ; VPOWERD_DEVICE_ID
    xor edi, edi
    int 20h
    dd 00010146h                  ; Get_DDB returns ECX
    pop edi
    xor eax, eax
    test ecx, ecx
    jz .done
    cmp dword [ecx+0Ch], 'VPOW'   ; DDB_Name
    jne .done
    cmp dword [ecx+10h], 'ERD '
    jne .done
    test word [ecx+0Ah], 2        ; DDB_DEVICE_INIT_DONE in DDB_Flags
    jz .done
    mov edx, [esp+4]              ; the service number
    cmp dword [ecx+34h], edx      ; DDB_Service_Table_Size
    jbe .done
    mov ecx, [ecx+30h]           ; DDB_Service_Table_Ptr
    test ecx, ecx
    jz .done
    cmp dword [ecx+4*edx], 0
    setne al
.done:
    ret

%ifndef WK_N51_VXD
global _WkW600PowerAvailable
_WkW600PowerAvailable:
    push dword 0Ah                ; _VPOWERD_Register_Power_Handler
    call _WkW120VpowerdService
    add esp, 4
    ret

; CONFIGMG.H for Me and the service tables on 98 SE and Me.
; First Edition has no slot 7Ch. Read the table before CONFIGMG's
; Device_Init so that drivers loaded by CONFIGMG can bind the name.
global _WkW600EjectAvailable
_WkW600EjectAvailable:
    push edi
    mov eax, 33h
    xor edi, edi
    int 20h
    dd 00010146h                  ; Get_DDB
    pop edi
    mov eax, -1                  ; the service table could not be verified
    test ecx, ecx
    jz .done
    cmp dword [ecx+0Ch], 'CONF'   ; DDB_Name
    jne .done
    cmp dword [ecx+10h], 'IGMG'
    jne .done
    cmp dword [ecx+34h], 7Ch      ; DDB_Service_Table_Size
    jbe .absent
    mov ecx, [ecx+30h]           ; DDB_Service_Table_Ptr
    test ecx, ecx
    jz .done
    xor eax, eax
    cmp dword [ecx+4*7Ch], 0
    setne al
.done:
    ret
.absent:
    xor eax, eax
    ret

WKW120_VXDCALL _WkW600RequestDeviceEjection, 0033007Ch, 2

global _WkW600VmmCurrentThread
_WkW600VmmCurrentThread:
    push edi
    int 20h
    dd 00010108h                  ; Get_Cur_Thread_Handle returns EDI
    mov eax, edi
    pop edi
    ret

WKW120_VXDCALL _WkW600CallOnMyStack, 0001018Ch, 4   ; VXDWRAPS.H, _Call_On_My_Stack
WKW120_VXDCALL _WkW600RegisterPower, 0026000Ah, 2    ; VPOWERD.H, _VPOWERD_Register_Power_Handler

; VMM.H mutex services and VXDLDR.H device list (record 0083, section 3.3).
WKW120_VXDCALL _WkW120CreateMutex, 00010101h, 2   ; _CreateMutex(boost, flags)
WKW120_VXDCALL _WkW120EnterMutex, 0001012Eh, 2
WKW120_VXDCALL _WkW120LeaveMutex, 0001012Fh, 1
global _WkW120GetDeviceList
_WkW120GetDeviceList:
    int 20h
    dd 00270005h
    ret

; Lazy binding checks the entry below the hook (record 0083, section 3.3).
global _WkW120ImageEntryPoint
_WkW120ImageEntryPoint:
    mov eax, [entry_previous]
    test eax, eax
    jz .service
    jmp eax                       ; cdecl, the caller's frame
.service:
    push dword [esp+4]
    int 20h
    dd 0027000Ah                  ; _PELDR_GetEntryPoint(module)
    add esp, 4
    ret

global _WkW120HookImageFree
_WkW120HookImageFree:
    push esi
    mov eax, 0027000Eh            ; _PELDR_FreeModule
    mov esi, image_free_hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    jc .refused
    ; ESI is the previous service (VMM.INC Hook_Device_Service); stored as
    ; well as through the HOOK_PROC header, so the chain never rests on it.
    mov [image_free_previous], esi
.refused:
    setnc al
    movzx eax, al
    pop esi
    ret

; The previous _PELDR_FreeModule, also used to release the supplement's
; counted references (record 0083, section 3.3).
global _WkW120ImageFreeNow
_WkW120ImageFreeNow:
    jmp dword [image_free_previous]

align 4
; VMM.INC BeginProc HOOK_PROC places the eight-byte header before
; the entry passed in ESI. VMM fills the slot named by its second jump.
    jmp short image_free_hook
    jmp dword [image_free_previous]
image_free_hook:
    push dword [esp]              ; caller's return address
    push dword [esp+12]           ; list
    push dword [esp+12]           ; module
    cld
    call _WkW120ImageFreeHook
    add esp, 12
    ret

; Gate NTKERN's duplicate load before VXDLDR counts the old module
; (record 0083, section 3.3).
global _WkW120HookLoad, _WkW120LoadModule2Below
_WkW120HookLoad:
    push esi
    mov eax, 00270012h            ; _PELDR_LoadModule2
    mov esi, load_hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    jc .refused
    mov [load_previous], esi
.refused:
    setnc al
    movzx eax, al
    pop esi
    ret

_WkW120LoadModule2Below:
    mov eax, [esp+4]
    push dword [eax+28]
    push dword [eax+24]
    push dword [eax+20]
    push dword [eax+16]
    push dword [eax+12]
    push dword [eax+8]
    push dword [eax+4]
    push dword [eax]
    call dword [load_previous]
    add esp, 32
    ret

align 4
; HOOK_PROC header, as for the image free hook above.
    jmp short load_hook
    jmp dword [load_previous]
load_hook:
    lea eax, [esp+4]             ; the service's eight cdecl arguments
    push dword [esp]             ; caller's return address
    push eax
    cld
    call _WkW120LoadHook
    add esp, 8
    ret

; The base reference and IoDeleteDevice load windows (record 0083,
; section 3.3): NTKERN.VXD asks _PELDR_GetEntryPoint for a driver image's entry
; just before DriverEntry and calls _PELDR_InitCompleted after it has
; succeeded. Each hook answers nonzero when it is in.
global _WkW120HookEntryAsked, _WkW120HookEntryCompleted
_WkW120HookEntryAsked:
    push esi
    mov eax, 0027000Ah            ; _PELDR_GetEntryPoint
    mov esi, entry_hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    jc .refused
    mov [entry_previous], esi ; the previous service, as for the free hook
.refused:
    setnc al
    movzx eax, al
    pop esi
    ret

_WkW120HookEntryCompleted:
    push esi
    mov eax, 00270010h            ; _PELDR_InitCompleted
    mov esi, completed_hook
    int 20h
    dd 00010090h                  ; Hook_Device_Service
    jc .refused
    mov [completed_previous], esi ; the previous service, as for the free hook
.refused:
    setnc al
    movzx eax, al
    pop esi
    ret

align 4
; HOOK_PROC headers, as for the image free hook above.
    jmp short entry_hook
entry_chain:
    jmp dword [entry_previous]
entry_hook:
    push dword [esp+4]            ; module
    call entry_chain              ; the service below: EAX the entry
    lea esp, [esp+4]              ; the service's flags kept
    pushfd
    push ecx
    push edx
    push eax
    push dword [esp+16]           ; the caller's return address
    push eax                      ; entry
    push dword [esp+28]           ; module
    cld
    call _WkW120EntryAsked
    add esp, 12
    test eax, eax
    pop eax                       ; the entry (pop leaves the flags)
    jz .entry_kept
    xor eax, eax                  ; refused: NTKERN unloads and fails the load
.entry_kept:
    pop edx
    pop ecx
    popfd
    ret

align 4
    jmp short completed_hook
completed_chain:
    jmp dword [completed_previous]
completed_hook:
    pushfd
    push ecx
    push edx
    push eax
    push dword [esp+16]           ; the caller's return address
    push dword [esp+24]           ; module
    cld
    call _WkW120EntryCompleted    ; before the service frees the INIT pages
    add esp, 8
    pop eax
    pop edx
    pop ecx
    popfd
    jmp completed_chain           ; the caller's frame, as the service expects

%ifndef WK_N51_VXD
; WkW120Ring0FileIo(function, ebx, ecx, edx, esi, unsigned long *result):
; IFSMgr_Ring0_FileIO (Windows 98 DDK IFS.H and IFSMGR.INC: device 0040h,
; service 32h), the function in EAX and its operands in EBX, ECX, EDX and
; ESI. Carry clear: EAX's answer to *result and 0 returned. Carry set: AX
; is IFSMgr's error code, returned zero-extended (1 should it be 0) with
; *result 0. Only WKW120.VXD calls it, for AVStream and the own KMDF pair.
global _WkW120Ring0FileIo
_WkW120Ring0FileIo:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    mov eax, [ebp+8]
    mov ebx, [ebp+12]
    mov ecx, [ebp+16]
    mov edx, [ebp+20]
    mov esi, [ebp+24]
    int 20h
    dd 00400032h                  ; IFSMgr_Ring0_FileIO
    mov edi, [ebp+28]
    jc .failed
    mov [edi], eax
    xor eax, eax
    jmp .done
.failed:
    mov dword [edi], 0
    movzx eax, ax                 ; the error code is AX (IFS.H)
    test eax, eax
    jnz .done
    inc eax
.done:
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret
; WkW120IfsMgrVersion(void): Get_DDB for IFSMgr (device 0040h, Windows 98
; DDK VMM.INC and IFSMGR.INC) and, only when it is there, IFSMgr_Get_Version
; (service 0): EAX the version, 0 when IFSMgr is absent or carry is set.
global _WkW120IfsMgrVersion
_WkW120IfsMgrVersion:
    push edi
    mov eax, 40h                  ; IFSMgr
    xor edi, edi
    int 20h
    dd 00010146h                  ; Get_DDB, ECX is DDB or zero
    xor eax, eax
    jecxz .done
    int 20h
    dd 00400000h                  ; IFSMgr_Get_Version
    jnc .done
    xor eax, eax
.done:
    pop edi
    ret
%endif

; Get_VMM_Version: AH.AL is the VMM's version (VMM.H), 4.90 on Me.
global _WkW120VmmVersion
_WkW120VmmVersion:
    int 20h
    dd 00010000h
    movzx eax, ax
    ret

; The interrupt flag saved and cleared, and put back: the hold table's
; lock (one processor; the supplement's work items run up to DISPATCH_LEVEL).
global _WkW120Mask, _WkW120Unmask
_WkW120Mask:
    pushfd
    cli
    pop eax
    ret

_WkW120Unmask:
    push dword [esp+4]
    popfd
    ret

align 4, db 0
image_free_previous: dd 0
load_previous: dd 0
entry_previous: dd 0
completed_previous: dd 0
%endif
WKW120_VXDCALL _WkW120HeapAllocate, 0001004Fh, 2    ; _HeapAllocate(bytes, flags)
WKW120_VXDCALL _WkW120HeapFree, 00010051h, 2        ; _HeapFree(address, flags)
WKW120_VXDCALL _WkW120RegOpenKey, 00010148h, 3      ; _RegOpenKey(key, subkey, &result)
WKW120_VXDCALL _WkW120RegCloseKey, 00010149h, 1     ; _RegCloseKey(key)
WKW120_VXDCALL _WkW120RegDeleteValue, 0001014Fh, 2  ; _RegDeleteValue(key, name)
WKW120_VXDCALL _WkW120RegQueryValueEx, 00010151h, 6 ; _RegQueryValueEx(key, name, reserved, &type, &data, &size)
WKW120_VXDCALL _WkW120RegSetValueEx, 00010152h, 6   ; _RegSetValueEx(key, name, reserved, type, &data, size)
WKW120_VXDCALL _WkW120RegFlushKey, 00010155h, 1     ; _RegFlushKey(key)
; The caller-buffer mapper (Windows 98 DDK VMM.H and VMM.INC).
WKW120_VXDCALL _WkW120LinPageLock, 00010063h, 3     ; _LinPageLock(page, count, flags)
WKW120_VXDCALL _WkW120LinPageUnLock, 00010064h, 3   ; _LinPageUnLock(page, count, flags)

; WkW120ConfigDirectory(void): the Windows folder, no trailing backslash, in
; EAX (Get_Config_Directory answers in EDX; VMM.H).
global _WkW120ConfigDirectory
_WkW120ConfigDirectory:
    int 20h
    dd 000100B7h
    mov eax, edx
    ret

%ifndef WK_N51_VXD

global _WkW120LogTime@0, _WkW120LogDisable@0, _WkW120LogRestore@4
_WkW120LogTime@0:
    int 20h
    dd 0001003Fh                  ; VMM.INC: Get_System_Time, milliseconds in EAX
    ret

_WkW120LogDisable@0:
    pushfd
    cli
    pop eax
    ret

_WkW120LogRestore@4:
    push dword [esp+4]
    popfd
    ret 4

; VMM.INC: Schedule_Global_Event runs the callback before returning to
; a VM. Unlike Call_Global_Event it does not invoke the callback inline.
; ESI is the callback on entry and the event handle on return.
global _WkW120ScheduleLogSave
_WkW120ScheduleLogSave:
    push esi
    xor edx, edx
    mov esi, log_save_event
    int 20h
    dd 0001000Eh
    mov eax, esi
    pop esi
    ret

log_save_event:
    pushfd
    pushad
    cld
    call _WkW120LogSaveEvent
    popad
    popfd
    ret

; VMM.INC: Schedule_Global_Event returns its handle in ESI. This is a
; candidate for D1 only. No shipping profile submits this event.
extern _WkW120ThreadDrainEvent
global _WkW120ScheduleThreadDrain
_WkW120ScheduleThreadDrain:
    push esi
    xor edx, edx
    mov esi, thread_drain_event
    int 20h
    dd 0001000Eh
    mov eax, esi
    pop esi
    ret

; Win98 DDK GlobalEventCallback has no return value and requires DF clear
; and interrupts enabled on return. Any subsequent wake is a new schedule.
thread_drain_event:
    pushad
    cld
    call _WkW120ThreadDrainEvent
    popad
    cld
    sti
    ret

%ifdef WK_W120_THREAD_CANDIDATE
; WinMe DDK VMM.H Set_Global_Time_Out: EAX = milliseconds, EDX = reference
; data, ESI = callback on entry and timeout handle on return.
extern _WkW120ThreadRetryDrain
global _WkW120SetThreadRetryTimer
_WkW120SetThreadRetryTimer:
    push esi
    mov eax, 10
    xor edx, edx
    mov esi, thread_retry_timer
    int 20h
    dd 0001003Ch
    mov eax, esi
    pop esi
    ret

thread_retry_timer:
    pushfd
    pushad
    cld
    call _WkW120ThreadRetryDrain
    popad
    popfd
    ret
%endif

global _WkW120IfsPresent, _WkW120FileCall
_WkW120IfsPresent:
    push edi
    mov eax, 0040h                 ; IFSMgr device ID
    xor edi, edi
    xor ecx, ecx
    int 20h
    dd 00010146h                  ; VMM.INC: Get_DDB, ECX is the DDB
    mov eax, ecx
    jnc .done
    xor eax, eax
.done:
    pop edi
    ret

; See vxd_plat.asm: input is WK_FILE_CALL, EAX and ECX are written back,
; and the return value is the carry flag from IFSMgr.INC's service 32h.
_WkW120FileCall:
    push ebx
    push esi
    push edi
    mov edi, [esp+16]
    mov eax, [edi]
    mov ebx, [edi+4]
    mov ecx, [edi+8]
    mov edx, [edi+12]
    mov esi, [edi+16]
    int 20h
    dd 00400032h                  ; IFSMgr_Ring0_FileIO
    mov edi, [esp+16]
    mov [edi], eax
    mov [edi+8], ecx
    setc al
    movzx eax, al
    pop edi
    pop esi
    pop ebx
    ret

; Out_Debug_String takes a NUL-terminated string in ESI (98/Me VMM.H).
global _WkW120OutDebugString
_WkW120OutDebugString:
    pushad
    mov esi, [esp+36]
    int 20h
    dd 000100C2h
    popad
    ret
%endif

; WkW120Debug sends shared text to the ring where present, then falls
; through to the port-only entry used for the legacy form.
global _WkW120Debug
_WkW120Debug:
%ifndef WK_N51_VXD
    cmp dword [esp+4], 0
    je _WkW120DebugPort
    cld
    push dword [esp+4]
    call _WkLogWrite@4            ; the MSVC driver build uses stdcall
%endif
global _WkW120DebugPort
_WkW120DebugPort:
    push esi
    mov esi, [esp+8]
    test esi, esi
    jz .done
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
