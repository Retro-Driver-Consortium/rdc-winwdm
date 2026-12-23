; The floating-point gate of design record 0184, section 4.2, item 4: while
; a floating-point pair is open (WkFpuDepth, vxd_sched.c, not 0), a VMM or
; VxD service that may block, switch or run VM code stops the system instead
; of being called. FPGATE goes directly before the int 20h, after the
; arguments and SEH_OUT; on the open path every register, ESP and EFLAGS are
; those the service would see without it. The services marked free here are
; record 0184's list; qa/vxd_fpgate_test.py compares the two. Service numbers
; are written as eight upper-case hexadecimal digits and h.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

extern _WkFpuDepth, _WkFpuNoSwitch, _WkFpuGateStop, _WkFpuReturnStop

%define FPFREE_00010000h            ; Get_VMM_Version
%define FPFREE_00010001h            ; Get_Cur_VM_Handle
%define FPFREE_00010003h            ; Get_Sys_VM_Handle
%define FPFREE_00010108h            ; Get_Cur_Thread_Handle
%define FPFREE_0001003Fh            ; Get_System_Time
%define FPFREE_0001000Eh            ; Schedule_Global_Event
%define FPFREE_00010012h            ; Cancel_Global_Event
%define FPFREE_0001003Ch            ; Set_Global_Time_Out
%define FPFREE_0001003Eh            ; Cancel_Time_Out
%define FPFREE_00010131h            ; Signal_Semaphore_No_Switch
%define FPFREE_00010061h            ; _CopyPageTable
%define FPFREE_00010106h            ; _GetThreadExecTime
%define FPFREE_000100C1h            ; Test_Debug_Installed
%define FPFREE_00010146h            ; Get_DDB
%define FPFREE_00010051h            ; _HeapFree
%define FPFREE_00010055h            ; _PageFree
%define FPFREE_0001011Fh            ; _PageDecommit
%define FPFREE_00010064h            ; _LinPageUnLock
%define FPFREE_0001006Ch            ; _MapPhysToLinear
%define FPFREE_00400040h            ; IFSMgr UniToBCS
%define FPFREE_00400042h            ; IFSMgr BCSToUni
%define FPFREE_00030004h            ; VPICD_Phys_EOI
%define FPFREE_00030008h            ; VPICD_Physically_Mask
%define FPFREE_00030009h            ; VPICD_Physically_Unmask
%define FPFREE_00040003h            ; VDMAD_Set_Region_Info
%define FPFREE_00040006h            ; VDMAD_Set_Phys_State
%define FPFREE_00040018h            ; VDMAD_Phys_Mask_Channel
%define FPFREE_00040019h            ; VDMAD_Phys_Unmask_Channel
%define FPFREE_0004001Ch            ; VDMAD_Get_Phys_Count
%define FPFREE_00050002h            ; VTD_Get_Interrupt_Period
%define FPFREE_00050007h            ; VTD_Get_Real_Time

; An entry of the VMM's into WINWDM, other than an interrupt's or a time-out
; callback's, returns with no pair open: the VMM may run VM code next.
; FPLEAVE goes directly before that entry's SEH_LEAVE and keeps every
; register and the flags (record 0184, section 4.2, item 3).
%macro FPLEAVE 0
    pushfd
    cmp dword [_WkFpuDepth], 0
    je %%closed
    call _WkFpuReturnStop               ; never returns
%%closed:
    popfd
%endmacro

%macro FPGATE 1
%ifndef FPFREE_%1
    pushfd
    cmp dword [_WkFpuDepth], 0
    jne %%stop
    popfd
    jmp short %%go
%%stop:
    popfd
    push dword %1
    call _WkFpuGateStop                 ; never returns
%%go:
%endif
%endmacro
