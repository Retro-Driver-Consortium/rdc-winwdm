; Static Windows enhanced-mode VxD. All code/data stays resident.
bits 32
section .text align=4
; The switch of FS at the edges (design record 0007, section 4, step 3).
%include "kernel/vxd_seh.inc"
global _WkDescriptor, _WkCodeStart
extern _WkVxdStart, _WkVxdStop, _WkVxdOpen, _WkVxdClose, _WkVxdQuery
extern _WkTargetVersion, _WkMatchTarget
extern _WkRunEvent
extern _WkAudioPm
extern _WkVxdStack, _WkVxdDeferred, _WkVxdPci, _WkAudioPolicyControl
%ifdef WK_KIT_LOAD
extern _WkVxdLoad                  ; test builds only (design record 0029, section 8)
%endif
%ifdef WK_PELDR_PROBE
extern _WkPeldrProbe               ; the probe of design record 0039, step 0 (qa/pldrprobe.c)
%endif
extern _WkStage2Reboot, _WkStage2SysVmTerminate
extern _WkPlatLogInit, _WkStage2DeviceInit, _WkStage2InitComplete, _WkStage2Kernel32Initialized, _WkStage2Kernel32Shutdown, _WkStage2NewDevnode, _WkStage2Exit
extern _WkVxdDestroyThread
extern _WkStage2Control
global _WkCreateSemaphore, _WkWaitSemaphore, _WkSignalSemaphore, _WkDestroySemaphore
global _WkYieldVM
global _WkGetSystemPages, _WkReturnSystemPages
global _WkMaskInterrupts, _WkRestoreInterrupts, _WkScheduleEvent, _WkCancelEvent
global @InterlockedExchange@8

; The start of WINWDM's code, the first of its .text (vxd.lnk links this
; object first); kernel/vxd_end.asm's _WkCodeEnd is its end (record 0007,
; section 4, step 7: the range whose faults the VMM gives WINWDM).
_WkCodeStart:
_WkDescriptor:
    dd 0
    dw 0300h, 07bd1h
    db 0, 1
    dw 0
    db 'WDMKIT  '
    dd 80000000h, control, 0, pm_api_entry
    dd 0, 0, 0, 0, 0

; Every system control comes through here: WINWDM's FS and a chain of its
; own for the body, the caller's put back; registers and flags as the body
; leaves them. System_Exit and Device_Reboot_Notify only write the one
; line that says the automatic log save is off (record 0093, section 4).
; The restart notification does no containment.
control:
    SEH_ENTER
    call control_body
    FPLEAVE
    SEH_LEAVE
    ret

control_body:
    cmp eax, 21h                   ; DESTROY_THREAD, EDI is the thread handle (VMM.INC)
    je .destroy_thread
    cmp eax, 23h                   ; W32_DEVICEIOCONTROL (Windows 9x)
    je .ioctl
    cmp eax, 4                     ; Sys_VM_Terminate (VMM.INC; record 0198)
    je .sys_vm_terminate
    cmp eax, 5                     ; System_Exit
    je .shutdown
    cmp eax, 17h                   ; Device_Reboot_Notify (Windows 98 DDK VMM.INC)
    je .reboot
    cmp eax, 22h                   ; PNP_NEW_DEVNODE (stage 2's devloader)
    je .devnode
    cmp eax, 2                     ; Init_Complete
    je .complete
    cmp eax, 31h                   ; Kernel32_Initialized (VMM.H; record 0021)
    je .kernel32
    cmp eax, 32h                   ; Kernel32_Shutdown (VMM.H; record 0021, section 3.5)
    je .kernel32_shutdown
    cmp eax, 1                     ; Device_Init
    jne .ok
    pushad
    cld
    call _WkPlatLogInit
%ifdef WK_PELDR_PROBE
    push dword 1                    ; Device_Init, before the kit's own start
    call _WkPeldrProbe
    add esp, 4
%endif
    call _WkVxdStart
    test eax, eax
    jz .failed
    call _WkTargetVersion
    mov esi, compact_ready
    cmp eax, 0600h
    jne .ready_message
    mov esi, ready
.ready_message:
    call debug_out
    call stage2_start
    popad
.ok:
    clc
    ret
.destroy_thread:
    pushad
    cld
    push edi
    call _WkVxdDestroyThread
    add esp, 4
    popad
    clc
    ret
.complete:
    pushad
    cld
%ifdef WK_PELDR_PROBE
    push dword 2                    ; Init_Complete
    call _WkPeldrProbe
    add esp, 4
%endif
    call _WkStage2InitComplete
    popad
    clc
    ret
.kernel32:
    pushad
    cld
    call _WkStage2Kernel32Initialized
    popad
    clc
    ret
.kernel32_shutdown:
    pushad
    cld
    call _WkStage2Kernel32Shutdown
    popad
    clc
    ret
.sys_vm_terminate:
    pushfd                          ; with the log off nothing changes, DF included
    pushad
    cld
    call _WkStage2SysVmTerminate
    popad
    popfd
    clc
    ret
.devnode:
    push ebx
    push ecx
    push edx
    push esi
    push edi
    push ebp
    cld
    push edx                        ; load type
    push ebx                        ; devnode
    call _WkStage2NewDevnode
    add esp, 8
    pop ebp
    pop edi
    pop esi
    pop edx
    pop ecx
    pop ebx
    ; Presentation dispatch marks explicit CONFIGRET in the high bit.
    btr eax, 31
    ret
.failed:
    mov esi, failed
    call debug_out
    popad
    stc
    ret
.shutdown:
    pushad
    cld
    call _WkStage2Exit
    call _WkVxdStop
    popad
    clc
    ret
.reboot:
    pushad
    cld
    call _WkStage2Reboot
    popad
    clc
    ret
.ioctl:
    pushad                          ; the gateway first (design record 0029)
    cld
    push esi                        ; DIOCParams
    call _WkStage2Control
    add esp, 4
    cmp eax, -1                     ; WK_GATE_PASS: the kit's
    je .kit
    mov [esp+28], eax               ; the Win32 error, through the saved EAX
    popad
    clc                             ; the compare above may have set it
    ret
.kit:
    popad
    mov eax, [esi+12]               ; DIOCParams.dioc_IOCtlCode
    test eax, eax                   ; DIOC_Open
    jz .open
    cmp eax, -1                     ; DIOC_CloseHandle
    je .close
    cmp eax, 83372400h              ; six read-only target match controls
    jb .ordinary
    cmp eax, 83372414h
    ja .unknown
    pushad
    cld
    push eax
    call _WkMatchTarget
    add esp, 4
    jmp .result
.ordinary:
    cmp eax, 83372004h              ; WK_IOCTL_DEFERRED
    je .defer
    cmp eax, 8337200ch              ; WK_IOCTL_STACK
    je .stack
    cmp eax, 83372010h              ; WK_IOCTL_PCI
    je .pci
    cmp eax, 83372020h              ; WK_IOCTL_AUDIO_POLICY
    je .audiopolicy
%ifdef WK_KIT_LOAD
    cmp eax, 8337201ch              ; WK_IOCTL_LOAD, test builds only
    je .load
%endif
    cmp eax, 83372000h              ; WK_IOCTL
    jne .unknown
    pushad
    cld
    call _WkVxdQuery
    jmp .result
.defer:
    pushad
    cld
    call _WkVxdDeferred
    jmp .result
.stack:
    pushad
    cld
    call _WkVxdStack
    jmp .result
.pci:
    pushad
    cld
    call pci_query
    jmp .result
.audiopolicy:
    pushad
    cld
    push esi                        ; DIOCParams
    call _WkAudioPolicyControl
    add esp, 4
    jmp .result
%ifdef WK_KIT_LOAD
.load:
    pushad
    cld
    push esi                        ; DIOCParams
    call _WkVxdLoad
    add esp, 4
    jmp .result
%endif
.open:
    pushad
    cld
    call _WkVxdOpen
    jmp .result
.close:
    pushad
    cld
    call _WkVxdClose
.result:
    test eax, eax
    popad
    jz .error
.success:
    xor eax, eax
    ret
.unknown:
    mov eax, 50                     ; ERROR_NOT_SUPPORTED
    ret
.error:
    mov eax, 31                     ; ERROR_GEN_FAILURE
    ret

; VMM supplies EBP = Client_Reg_Struc. Return the result through client AX.
; Legacy queries and AUDIO_VERSION take no addresses or lengths. Audio
; 5751h..575Dh take a bounded, versioned request at client DS:SI in the
; System VM. WkAudioPm checks and copies it; no selector or address escapes
; the synchronous call (design record 0049, section 3).
pm_api_entry:
    SEH_ENTER
    call pm_api
    FPLEAVE
    SEH_LEAVE
    ret

pm_api:
    pushad
    cld
    cmp word [ebp+28], 5744h        ; return the compiled WDM target
    jne .test_pci
    call _WkTargetVersion
    jmp .reply
.test_pci:
    cmp word [ebp+28], 5743h
    jne .test_audio
    call pci_query
    jmp .signature
.test_audio:
    movzx eax, word [ebp+28]
    cmp eax, 5750h
    jb .control
    cmp eax, 575Dh
    ja .control
    test dword [ebp+2ch], 20000h     ; EFLAGS.VM, before reading client DS
    jnz .audio_denied
    mov edx, ebx                    ; VMM supplies the calling VM in EBX
    push edx
    VMMINT 00010003h                ; Get_Sys_VM_Handle -> EBX
    pop edx
    cmp ebx, edx
    jne .audio_denied
    push ebx
    movzx ecx, word [ebp+4]         ; Client_SI
    push ecx
    movzx ecx, word [ebp+3ch]       ; Client_DS
    push ecx
    movzx eax, word [ebp+28]
    push eax
    call _WkAudioPm
    add esp, 16
    jmp .reply
.audio_denied:
    movzx eax, word [ebp+28]
    sub eax, 5750h
    setnz al                       ; VERSION: 0, requests: WK_AUDIO_INVALID
    movzx eax, al
    jmp .reply
.control:
    call _WkVxdQuery
    test eax, eax
    jz .reply
    call _WkVxdDeferred
.signature:
    test eax, eax
    jz .reply
    mov eax, 574bh
.reply:
    mov [ebp+28], ax                ; Client_AX
    popad
    ret

; Stage 2 starts after the kit's own start; its failure is logged and does
; not fail the kit.
stage2_start:
    call _WkStage2DeviceInit
    test eax, eax
    jnz .started
    mov esi, stage2_failed
    call debug_out
.started:
    ret

debug_out:
    cld
.next:
    lodsb
    test al, al
    jz .done
    out 0e9h, al                    ; QEMU isa-debugcon
    jmp .next
.done:
    ret

pci_query:
    call _WkVxdPci
    push eax
    mov esi, pci_failed
    test eax, eax
    jz .log
    mov esi, pci_passed
.log:
    call debug_out
    pop eax
    ret
_WkMaskInterrupts:
    pushfd
    cli
    pop eax
    test eax, 0200h
    setz al
    movzx eax, al
    add eax, eax                    ; enabled -> PASSIVE_LEVEL, masked -> DISPATCH_LEVEL
    ret

@InterlockedExchange@8:
    mov eax, edx
    xchg eax, [ecx]                 ; x86 memory XCHG is atomic on the 386
    ret

_WkRestoreInterrupts:
    cmp byte [esp+4], 0
    jne .done
    sti
.done:
    ret

_WkScheduleEvent:
    push esi
    mov esi, run_event
    xor edx, edx
    VMMINT 0001000Eh                    ; VMM Schedule_Global_Event (Windows 3.0+)
    mov eax, esi
    pop esi
    ret

_WkCancelEvent:
    push esi
    mov esi, [esp+8]
    VMMINT 00010012h                    ; VMM Cancel_Global_Event
    pop esi
    ret

run_event:
    SEH_ENTER
    call run_event_body
    FPLEAVE
    SEH_LEAVE
    ret

run_event_body:
    pushad
    cld
    call _WkRunEvent
    test eax, eax
    mov esi, passed
    jnz .log
    mov esi, failed
.log:
    call debug_out
    popad
    ret

_WkCreateSemaphore:
    xor ecx, ecx                    ; initial token count
    VMMINT 00010025h
    jnc .done
    xor eax, eax
.done:
    ret
_WkWaitSemaphore:
    mov eax, [esp+4]
    mov ecx, 5                      ; Block_Svc_Ints | Block_Enable_Ints
    VMMINT 00010027h
    ret
; Record 0184, section 4.2, item 4: inside a floating-point pair on VMM 4.x
; the semaphore is signalled without a switch; on VMM 3.x, which has no
; Signal_Semaphore_No_Switch, the gate stops as for any other service.
_WkSignalSemaphore:
    mov eax, [esp+4]
    cmp dword [_WkFpuDepth], 0
    je .switching
    cmp dword [_WkFpuNoSwitch], 0
    je .switching
    VMMINT 00010131h                    ; Signal_Semaphore_No_Switch
    ret
.switching:
    VMMINT 00010028h
    ret
_WkDestroySemaphore:
    mov eax, [esp+4]
    VMMINT 00010026h
    ret
_WkYieldVM:
    VMMINT 00010038h                    ; VMM Release_Time_Slice
    ret

_WkGetSystemPages:
    mov ecx, [esp+4]
    SEH_OUT
    push dword 081h                 ; PageLocked | PageZeroInit
    push dword 0                    ; physical address output, unused
    push dword 0                    ; maximum physical page
    push dword 0                    ; minimum physical page
    push dword 0                    ; alignment mask
    push dword 0                    ; VM handle, zero for PG_SYS
    push dword 1                    ; PG_SYS
    push ecx
    FPGATE 00010053h
    int 20h
    dd 00010053h                    ; VMM _PageAllocate
    add esp, 32
    SEH_LEAVE
    mov ecx, [esp+8]
    mov [ecx], eax                  ; handle for _PageFree
    test eax, eax
    jz .done
    mov eax, edx                    ; linear system address
.done:
    ret

_WkReturnSystemPages:
    mov eax, [esp+4]
    SEH_OUT
    push dword 0
    push eax
    FPGATE 00010055h
    int 20h
    dd 00010055h                    ; VMM _PageFree
    add esp, 8
    SEH_LEAVE
    ret

%ifdef WK_PELDR_PROBE
; VXDLDR's PE loader services, cdecl (Windows 98 DDK, inc/win98/VXDLDR.H;
; device 27h), for the probe of design record 0039, step 0 only.
VXDCALL _WkPeldrGetModuleHandle, 00270008h, 1    ; _PELDR_GetModuleHandle(file name)
VXDCALL _WkPeldrGetProcAddress, 0027000Bh, 3    ; _PELDR_GetProcAddress(module, name, list)
VXDCALL _WkPeldrAddExportTable, 0027000Ch, 9    ; _PELDR_AddExportTable
VXDCALL _WkPeldrRemoveExportTable, 0027000Dh, 2    ; _PELDR_RemoveExportTable(table, list)
VXDCALL _WkPeldrLoadModule, 00270007h, 3    ; _PELDR_LoadModule(module out, file name, list)
VXDCALL _WkPeldrGetEntryPoint, 0027000Ah, 1    ; _PELDR_GetEntryPoint(module)
VXDCALL _WkPeldrFreeModule, 0027000Eh, 2    ; _PELDR_FreeModule(module, list)
%endif

compact_ready db 'WINWDM: DriverEntry and control device ready, two-device stack verified',13,10,0
ready db 'WINWDM: DriverEntry and control device ready, seven-device stack and 5000-byte extension verified',13,10,0
passed db 'WINWDM: filter stack, deferred completion and cancellation PASS',13,10,0
failed db 'WINWDM: kernel check FAIL',13,10,0
pci_passed db 'WINWDM: QEMU PCI port counter 2, PnP and D3/D0 PASS, pending I/O drained on removal',13,10,0
stage2_failed db 'WINWDM: stage 2 failed to start',13,10,0
pci_failed db 'WINWDM: QEMU PCI test device absent or test failed',13,10,0
