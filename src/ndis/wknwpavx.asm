; WKNWPA.VXD's descriptor block, control procedure, callbacks and calls of
; the VMM and NDIS.VXD (design record 0036, section 3.3, "The VxD
; transport"; question 492); the rest is ndis/wknwpav.c. A dynamic VxD, as
; the Windows 98 DDK's packet sample is (its VPACKET.DEF, VXD ... DYNAMIC),
; loaded by NDIS.VXD from the protocol's DeviceVxDs value (ndis/wknwpa.inf)
; and opened by a program as \\.\WKNWPA.VXD.
;
; Each service is reached by int 20h and its dword, which the VMM's dynamic
; link turns into a call or, with the jump bit (8000h), a jump: NDIS.VXD's
; services (device 0028h) by a jump, so that the stdcall C caller's return
; address and arguments are the service's own, as the DDK's LIBNDIS.CLB
; stubs reach them; their numbers are their places in the Ndis service
; table of the Windows 98 DDK's inc/win98/NDIS.INC, counted from 0. The
; VMM's numbers are those kernel/vxd_plat.asm and kernel/vxd.asm give.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

global _WkvDdb
extern _WkvInit@0, _WkvIoControl@4, _WkvOnEvent@0, _WkvOnTimeOut@4

; The VxD descriptor block of the Windows 98 DDK's VMM.INC (VxD_Desc_Block):
; SDK version 4.0Ah, no device id of its own (UNDEFINED_DEVICE_ID), version
; 3.10 as the sample's, PROTOCOL_Init_Order of inc/win98/NETVXD.INC
; (VNETBIOS_INIT_ORDER 54000000h + 2000h + 2000h + 2000h).
_WkvDdb:
    dd 0                            ; DDB_Next
    dw 040Ah                        ; DDB_SDK_Version
    dw 0                            ; DDB_Req_Device_Number
    db 3, 10                        ; DDB_Dev_Major_Version, DDB_Dev_Minor_Version
    dw 0                            ; DDB_Flags
    db 'WKNWPA  '                   ; DDB_Name: the protocol's name, which NDIS binds by
    dd 54006000h                    ; DDB_Init_Order
    dd control                      ; DDB_Control_Proc
    dd 0, 0, 0, 0                   ; V86 and PM API procedures and CS:IPs: none
    dd 0                            ; DDB_Reference_Data
    dd 0, 0                         ; DDB_Service_Table_Ptr, DDB_Service_Table_Size
    dd 0                            ; DDB_Win32_Service_Table
    dd 50726576h                    ; DDB_Prev, 'Prev' as MASM stores it
    dd 50h                          ; DDB_Size
    dd 52737631h, 52737632h, 52737633h  ; 'Rsv1', 'Rsv2', 'Rsv3'

; The system controls. EAX the message; for W32_DEVICEIOCONTROL ESI the
; DIOCParams, EAX the answer (0 or a Win32 error).
control:
    cmp eax, 23h                    ; W32_DEVICEIOCONTROL
    je .ioctl
    cmp eax, 1Bh                    ; Sys_Dynamic_Device_Init
    je .init
    cmp eax, 1                      ; Device_Init, should it be loaded statically
    je .init
    cmp eax, 1Ch                    ; Sys_Dynamic_Device_Exit: it stays loaded
    je .refuse
    clc
    ret
.init:
    push ebx
    push esi
    push edi
    push ebp
    cld
    call _WkvInit@0
    pop ebp
    pop edi
    pop esi
    pop ebx
    test eax, eax
    jz .refuse
    clc
    ret
.refuse:
    stc
    ret
.ioctl:
    push ebx
    push esi
    push edi
    push ebp
    cld
    push esi
    call _WkvIoControl@4
    pop ebp
    pop edi
    pop esi
    pop ebx
    clc
    ret

; The global event's callback (Schedule_Global_Event): it returns with
; interrupts on and the direction flag clear, as the VMM asks.
event_callback:
    push ebx
    push esi
    push edi
    push ebp
    cld
    call _WkvOnEvent@0
    pop ebp
    pop edi
    pop esi
    pop ebx
    cld
    sti
    ret

; A time-out's callback (Set_Global_Time_Out): EDX the reference data.
timeout_callback:
    push ebx
    push esi
    push edi
    push ebp
    cld
    push edx
    call _WkvOnTimeOut@4
    pop ebp
    pop edi
    pop esi
    pop ebx
    ret

; ------------------------------------------------------------ the VMM, cdecl

global _WkvLock, _WkvUnlock, _WkvHeapAllocate, _WkvHeapFree
global _WkvCreateSemaphore, _WkvDestroySemaphore, _WkvWaitSemaphore, _WkvSignalSemaphore
global _WkvScheduleEvent, _WkvSetTimeOut, _WkvCancelTimeOut

; WkvLock(void): the flags, then interrupts off (one processor).
_WkvLock:
    pushfd
    pop eax
    cli
    ret

; WkvUnlock(flags): interrupts on again if they were.
_WkvUnlock:
    test dword [esp+4], 200h
    jz .off
    sti
.off:
    ret

; The cdecl heap services, by a jump: the caller's arguments are theirs.
_WkvHeapAllocate:
    int 20h
    dd 0001004Fh | 8000h            ; _HeapAllocate(bytes, flags)
_WkvHeapFree:
    int 20h
    dd 00010051h | 8000h            ; _HeapFree(address, flags)

; WkvCreateSemaphore(void): a semaphore with no token, or 0.
_WkvCreateSemaphore:
    xor ecx, ecx
    int 20h
    dd 00010025h                    ; Create_Semaphore: EAX = handle, carry on error
    jnc .done
    xor eax, eax
.done:
    ret

_WkvDestroySemaphore:
    mov eax, [esp+4]
    int 20h
    dd 00010026h                    ; Destroy_Semaphore
    ret

_WkvWaitSemaphore:
    mov eax, [esp+4]
    mov ecx, 5                      ; Block_Svc_Ints | Block_Enable_Ints
    int 20h
    dd 00010027h                    ; Wait_Semaphore
    ret

; Never switches and keeps the interrupt mask.
_WkvSignalSemaphore:
    mov eax, [esp+4]
    int 20h
    dd 00010131h                    ; Signal_Semaphore_No_Switch
    ret

_WkvScheduleEvent:
    push esi
    mov esi, event_callback
    xor edx, edx
    int 20h
    dd 0001000Eh                    ; Schedule_Global_Event: ESI = handle
    pop esi
    ret

; WkvSetTimeOut(milliseconds, reference): the handle, or 0.
_WkvSetTimeOut:
    push esi
    mov eax, [esp+8]
    mov edx, [esp+12]
    mov esi, timeout_callback
    int 20h
    dd 0001003Ch                    ; Set_Global_Time_Out: ESI = handle
    mov eax, esi
    pop esi
    ret

_WkvCancelTimeOut:
    push esi
    mov esi, [esp+8]
    int 20h
    dd 0001003Eh                    ; Cancel_Time_Out
    pop esi
    ret

%ifdef WKNWPA_TRACE
; Keep one line together even if a callback interrupts the caller.
global _WkvTraceWrite
_WkvTraceWrite:
    mov edx, [esp+4]
    pushfd
    cli
.next:
    mov al, [edx]
    test al, al
    jz .done
    out 0E9h, al
    inc edx
    jmp .next
.done:
    popfd
    ret
    db "WKNWPA_TRACE", 0            ; installer/check_wpa.py rejects this build
%endif

; ------------------------------------------------------------ NDIS.VXD, stdcall

%macro NDISJMP 2
global %1
%1:
    int 20h
    dd 00280000h | %2 | 8000h
%endmacro

NDISJMP _NdisAllocatePacketPool@16, 16h   ; NdisAllocatePacketPool
NDISJMP _NdisFreePacketPool@4, 17h        ; NdisFreePacketPool
NDISJMP _NdisAllocatePacket@12, 18h       ; NdisAllocatePacket
NDISJMP _NdisReinitializePacket@4, 19h    ; NdisReinitializePacket
NDISJMP _NdisFreePacket@4, 1Ah            ; NdisFreePacket
NDISJMP _NdisAllocateBufferPool@12, 1Ch   ; NdisAllocateBufferPool
NDISJMP _NdisFreeBufferPool@4, 1Dh        ; NdisFreeBufferPool
NDISJMP _NdisAllocateBuffer@20, 1Eh       ; NdisAllocateBuffer
NDISJMP _NdisFreeBuffer@4, 20h            ; NdisFreeBuffer
NDISJMP _NdisChainBufferAtFront@8, 23h    ; NdisChainBufferAtFront
NDISJMP _NdisRegisterProtocol@16, 29h     ; NdisRegisterProtocol
NDISJMP _NdisOpenAdapter@44, 2Bh          ; NdisOpenAdapter
NDISJMP _NdisCloseAdapter@8, 2Ch          ; NdisCloseAdapter
NDISJMP _NdisSend@12, 2Dh                 ; NdisSend
NDISJMP _NdisRequest@12, 30h              ; NdisRequest
NDISJMP _NdisCompleteBindAdapter@12, 52h  ; NdisCompleteBindAdapter
NDISJMP _NdisCompleteUnbindAdapter@8, 53h ; NdisCompleteUnbindAdapter
