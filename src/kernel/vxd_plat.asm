; Stage 2 of the VMM backend (design record 0004): the Windows 95
; platform's thunks to the VMM and its VxDs. Service numbers are those of
; the Windows 98 SE DDK's tables with only WIN40SERVICES defined (CONFIGMG's
; within version 4.0 except the guarded problem setter, record 0057).
;
; The cdecl services are reached by a call of their own (VXDCALL,
; vxd_seh.inc), which copies the C caller's arguments below the switch of FS
; of design record 0007, section 4, step 3, so that the C prototypes of
; vxd_host.h and vxd_vmm.h still map onto them one to one; every other call
; into the VMM or a VxD has the switch round its int 20h (VMMINT), and each
; entry of the VMM's into stage 2 takes WINWDM's FS and a chain of its own
; (SEH_ENTER, SEH_LEAVE).
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

%include "kernel/vxd_seh.inc"

extern _WkPlatOnEvent, _WkPlatOnTimeOut, _WkPlatOnTick, _WkIrqDispatch

%ifdef WK_FS_COUNT
global _WkFsEntries, _WkFsOther, _WkFsLast

; Built only with WK_FS_COUNT, the test option of the FS readings (the Makefile's
; fsdiag target); a release image carries none of it.
; Each of the VMM's calls into stage 2 counts its entries, and those whose FS
; is not the flat data selector the VMM gives DS, with the last such FS: what
; FS the VMM's own handlers run with (design record 0007, section 4, step 1).
; 0 the pass's event, 1 the time-out, 2 the tick, 3 a hardware interrupt.
%macro FSSEEN 1
    push eax
    push edx
    mov eax, fs
    mov edx, ds
    inc dword [_WkFsEntries + %1*4]
    cmp ax, dx
    je %%same
    inc dword [_WkFsOther + %1*4]
    movzx eax, ax
    mov [_WkFsLast + %1*4], eax
%%same:
    pop edx
    pop eax
%endmacro
%else
%macro FSSEEN 1
%endmacro
%endif

; ------------------------------------------------------------ VMM, cdecl
VXDCALL _WkVmmHeapAllocate, 0001004Fh, 2    ; _HeapAllocate(bytes, flags)
VXDCALL _WkIfsUniToBcs, 00400040h, 5
VXDCALL _WkIfsBcsToUni, 00400042h, 4
VXDCALL _WkVmmGetPhysPageInfo, 0001015Dh, 3
VXDCALL _WkVmmThreadExecTime, 00010106h, 1   ; Windows 95 VMM.H: _GetThreadExecTime
VXDCALL _WkVmmHeapFree, 00010051h, 2    ; _HeapFree(address, flags)
VXDCALL _WkVmmPageFree, 00010055h, 2    ; _PageFree(handle, flags)
VXDCALL _WkVmmFreePageCounts, 0001005Ah, 1 ; _GetFreePageCount(flags), EDX:EAX
VXDCALL _WkVmmCopyPageTable, 00010061h, 4    ; _CopyPageTable(page, count, buffer, flags)
VXDCALL _WkVmmMapPhysToLinear, 0001006Ch, 3    ; _MapPhysToLinear(physical, bytes, flags)
VXDCALL _WkVmmPageCheckLinRange, 00010067h, 3
VXDCALL _WkVmmSelectorMapFlat, 0001006Eh, 3
; _GetDescriptor(selector, VM, flags) returns EDX:EAX.
VXDCALL _WkVmmGetDescriptor, 0001007Bh, 3
VXDCALL _WkVmmLinPageLock, 00010063h, 3    ; _LinPageLock(page, count, flags)
VXDCALL _WkVmmLinPageUnLock, 00010064h, 3    ; _LinPageUnLock(page, count, flags)
VXDCALL _WkVmmPageReserve, 0001011Dh, 3    ; _PageReserve(page, count, flags)
VXDCALL _WkVmmPageCommit, 0001011Eh, 5    ; _PageCommit(page, count, pager, pagerdata, flags)
VXDCALL _WkVmmPageDecommit, 0001011Fh, 3    ; _PageDecommit(page, count, flags)
VXDCALL _WkVmmPageModifyPermissions, 00010133h, 4
global _WkVmmSupervisorWriteProtect
_WkVmmSupervisorWriteProtect:
    mov eax, cr0
    and eax, 00010000h
    ret
VXDCALL _WkVmmPageCommitPhys, 00010128h, 4    ; _PageCommitPhys(page, count, physical page, flags)
VXDCALL _WkVmmRegOpenKey, 00010148h, 3    ; _RegOpenKey
VXDCALL _WkVmmRegCloseKey, 00010149h, 1    ; _RegCloseKey
VXDCALL _WkVmmRegFlushKey, 00010155h, 1    ; _RegFlushKey (VMM.H service table)
VXDCALL _WkVmmRegCreateKey, 0001014Ah, 3    ; _RegCreateKey
VXDCALL _WkVmmRegDeleteKey, 0001014Bh, 2    ; _RegDeleteKey
VXDCALL _WkVmmRegEnumKey, 0001014Ch, 4    ; _RegEnumKey
VXDCALL _WkVmmRegDeleteValue, 0001014Fh, 2    ; _RegDeleteValue
VXDCALL _WkVmmRegEnumValue, 00010150h, 8    ; _RegEnumValue
VXDCALL _WkVmmRegQueryValueEx, 00010151h, 6    ; _RegQueryValueEx
VXDCALL _WkVmmRegSetValueEx, 00010152h, 6    ; _RegSetValueEx
VXDCALL _WkVmmAllocateGdtSelector, 00010076h, 3 ; _Allocate_GDT_Selector(DescDWORD1, DescDWORD2, flags)
VXDCALL _WkVmmFreeGdtSelector, 00010077h, 2    ; _Free_GDT_Selector(selector, flags)

; ------------------------------------------------------- CONFIGMG, cdecl
; CONFIGMG.H's Get_Version wrapper reads the version from AX.
global _WkCmGetVersion
_WkCmGetVersion:
    VMMINT 00330000h                    ; _CONFIGMG_Get_Version
    movzx eax, ax
    ret

VXDCALL _WkCmLocateDevNode, 00330002h, 3  ; _CONFIGMG_Locate_DevNode
VXDCALL _WkCmGetParent, 00330003h, 3  ; _CONFIGMG_Get_Parent
VXDCALL _WkCmGetChild, 00330004h, 3  ; _CONFIGMG_Get_Child
VXDCALL _WkCmGetSibling, 00330005h, 3  ; _CONFIGMG_Get_Sibling
VXDCALL _WkCmGetDeviceID, 00330007h, 4  ; _CONFIGMG_Get_Device_ID
VXDCALL _WkCmCreateDevNode, 0033000Bh, 4  ; _CONFIGMG_Create_DevNode
VXDCALL _WkCmQueryRemoveSubTree, 0033000Ch, 2  ; _CONFIGMG_Query_Remove_SubTree
VXDCALL _WkCmRemoveSubTree, 0033000Dh, 2  ; _CONFIGMG_Remove_SubTree
VXDCALL _WkCmRegisterDeviceDriver, 0033000Eh, 4 ; _CONFIGMG_Register_Device_Driver
VXDCALL _WkCmRegisterEnumerator, 0033000Fh, 3  ; _CONFIGMG_Register_Enumerator
VXDCALL _WkCmReenumerateDevNode, 00330033h, 2  ; _CONFIGMG_Reenumerate_DevNode
VXDCALL _WkCmSetupDevNode, 00330034h, 2  ; _CONFIGMG_Setup_DevNode
VXDCALL _WkCmGetDevNodeStatus, 00330036h, 4  ; _CONFIGMG_Get_DevNode_Status
VXDCALL _WkCmGetAllocLogConf, 0033003Bh, 3  ; _CONFIGMG_Get_Alloc_Log_Conf
VXDCALL _WkCmGetDevNodeKey, 0033003Dh, 5  ; _CONFIGMG_Get_DevNode_Key
VXDCALL _WkCmReadRegistryValue, 0033003Eh, 7  ; _CONFIGMG_Read_Registry_Value
VXDCALL _WkCmWriteRegistryValue, 0033003Fh, 7  ; _CONFIGMG_Write_Registry_Value
VXDCALL _WkCmGetDriverRef, 00330048h, 3     ; _CONFIGMG_Get_Device_Driver_Private_DWord
VXDCALL _WkCmCallAtAppyTime, 0033004Eh, 3  ; _CONFIGMG_Call_At_Appy_Time
VXDCALL _WkCmSetDevNodeProblem, 0033007Ah, 3 ; _CONFIGMG_Set_DevNode_Problem (guarded in vxd_cm95.c)

; MMDEVLDR's Win95 service takes the CONFIGMG callback and its reference
; in registers (design record 0049).
extern _WkMediaConfig
global _WkMediaRegisterDriver
_WkMediaRegisterDriver:
    push ebx
    mov eax, [esp+8]
    mov ebx, media_config
    mov ecx, [esp+12]
    VMMINT 044A0000h
    pop ebx
    ret

; ---------------------------------------------- VMM, register interfaces
global _WkVmmPageAllocate, _WkVmmSystemTime, _WkVmmScheduleEvent, _WkVmmCancelEvent
global _WkVmmSetTimeOut, _WkVmmCancelTimeOut, _WkVmmConfigDirectory, _WkVmmGetDdb, _WkVmmGetVersion

; WkVmmPageAllocate(pages, type, vm, alignMask, minPhys, maxPhys, physical,
; flags, handle): _PageAllocate returns its handle in EAX and the linear
; address in EDX, which a C prototype cannot take; this thunk returns the
; linear address and stores the handle.
_WkVmmPageAllocate:
    push ebp
    mov ebp, esp
    SEH_OUT
    push dword [ebp+36]             ; flags
    push dword [ebp+32]             ; physical address output
    push dword [ebp+28]             ; maximum physical page
    push dword [ebp+24]             ; minimum physical page
    push dword [ebp+20]             ; alignment mask
    push dword [ebp+16]             ; VM handle
    push dword [ebp+12]             ; type
    push dword [ebp+8]              ; pages
    FPGATE 00010053h
    int 20h
    dd 00010053h                    ; _PageAllocate
    add esp, 32
    SEH_LEAVE
    mov ecx, [ebp+40]
    mov [ecx], eax                  ; handle for _PageFree
    test eax, eax
    jz .done
    mov eax, edx                    ; linear address
.done:
    pop ebp
    ret

; The VMM's reentry count, 0 when it is not reentered (record 0198,
; section 4: no file call then). An asynchronous service, all kits' VMM.INC.
global _WkVmmReenterCount
_WkVmmReenterCount:
    VMMINT 00010006h                    ; Get_VMM_Reenter_Count: ECX
    mov eax, ecx
    ret

_WkVmmSystemTime:
    VMMINT 0001003Fh                    ; Get_System_Time: EAX = milliseconds
    ret

global _WkPlatPerformanceTicks
_WkPlatPerformanceTicks:
    VMMINT 00050007h                    ; VTD_Get_Real_Time: EDX:EAX = PIT ticks
    ret

global _WkVtdInterruptPeriod
_WkVtdInterruptPeriod:
    VMMINT 00050002h                    ; VTD_Get_Interrupt_Period
    ret

; Record 0184, section 5: the VTD's version and range, and a minimum
; period begun and ended (in all three kits' VTD tables). Get_Version gives
; AX the version, EBX the fastest and ECX the slowest period in ms;
; Begin and End take EAX the period and clear the carry on success.
global _WkVtdGetVersion, _WkVtdBeginMinPeriod, _WkVtdEndMinPeriod
_WkVtdGetVersion:                       ; (PULONG fastest, PULONG slowest)
    push ebx
    VMMINT 00050000h                    ; VTD_Get_Version
    movzx eax, ax
    mov edx, [esp+8]
    mov [edx], ebx
    mov edx, [esp+12]
    mov [edx], ecx
    pop ebx
    ret
_WkVtdBeginMinPeriod:                   ; (ms): 1 when set
    mov eax, [esp+4]
    VMMINT 00050003h                    ; VTD_Begin_Min_Int_Period
    mov eax, 0
    setnc al
    ret
_WkVtdEndMinPeriod:                     ; (ms): 1 when removed
    mov eax, [esp+4]
    VMMINT 00050004h                    ; VTD_End_Min_Int_Period
    mov eax, 0
    setnc al
    ret

; WkVmmScheduleEvent(void): the stage-2 pass's global event; handle or 0.
_WkVmmScheduleEvent:
    push esi
    mov esi, event_thunk
    xor edx, edx
    VMMINT 0001000Eh                    ; Schedule_Global_Event: ESI = handle
    mov eax, esi
    pop esi
    ret

_WkVmmCancelEvent:
    push esi
    mov esi, [esp+8]
    VMMINT 00010012h                    ; Cancel_Global_Event
    pop esi
    ret

; WkVmmSetTimeOut(milliseconds, which): which 0 is the one-shot pass
; time-out, 1 the 10 ms tick; returns the time-out handle or 0.
_WkVmmSetTimeOut:
    push esi
    mov eax, [esp+8]
    mov esi, timeout_thunk
    cmp dword [esp+12], 0
    je .set
    mov esi, tick_thunk
.set:
    xor edx, edx
    VMMINT 0001003Ch                    ; Set_Global_Time_Out: ESI = handle
    mov eax, esi
    pop esi
    ret

_WkVmmCancelTimeOut:
    push esi
    mov esi, [esp+8]
    VMMINT 0001003Eh                    ; Cancel_Time_Out
    pop esi
    ret

; Init-time only: EDX = the Windows folder.
_WkVmmConfigDirectory:
    VMMINT 000100B7h                    ; Get_Config_Directory
    mov eax, edx
    ret

; Win98 SE DDK VMM.INC and DEBUG.INC: ZF set when no debugger is installed.
global _WkVmmTestDebugInstalled
_WkVmmTestDebugInstalled:
    pushad
    VMMINT 000100C1h                    ; Test_Debug_Installed
    setnz al
    movzx eax, al
    mov [esp+28], eax
    popad
    ret

; WkVmmGetVersion(void): AH.AL, the VMM's version (service 0, in every VMM's
; table: VMM.H "MUST REMAIN SERVICE 0"; it uses EAX, ECX and EDX, as VXDWRAPS.H
; touches them).
_WkVmmGetVersion:
    VMMINT 00010000h                    ; Get_VMM_Version
    movzx eax, ax
    ret

; WkVmmGetDdb(name): the DDB of the VxD of that 8-character name, or 0.
; A VMM 4.0 service: the caller checks the version first.
_WkVmmGetDdb:
    push edi
    xor eax, eax                    ; device id 0: look up by name
    mov edi, [esp+8]
    xor ecx, ecx
    VMMINT 00010146h                    ; Get_DDB: ECX = DDB or 0
    mov eax, ecx
    jnc .done
    xor eax, eax
.done:
    pop edi
    ret

event_thunk:
    FSSEEN 0
    SEH_ENTER
    pushad
    cld
    call _WkPlatOnEvent
    popad
    FPLEAVE
    SEH_LEAVE
    ret

timeout_thunk:
    FSSEEN 1
    SEH_ENTER
    pushad
    cld
    call _WkPlatOnTimeOut
    popad
    SEH_LEAVE
    ret

tick_thunk:
    FSSEEN 2
    SEH_ENTER
    pushad
    cld
    call _WkPlatOnTick
    popad
    SEH_LEAVE
    ret

; IFSMgr BCSToUni (Windows 95 DDK IFSMGR.INC and IFS.H). The
; KMDF caller needs EDX's MAP_FLAG_TRUNCATE; the byte count is in EAX.
global _WkPlatBcsToUni
_WkPlatBcsToUni:
    push ebp
    mov ebp, esp
    SEH_OUT
    push dword 0                       ; BCS_WANSI
    push dword [ebp+16]                ; source bytes
    push dword [ebp+12]                ; source
    push dword [ebp+8]                 ; target
    FPGATE 00400042h
    int 20h
    dd 00400042h                       ; BCSToUni
    lea esp, [esp+16]
    SEH_LEAVE
    mov eax, edx
    pop ebp
    ret

; --------------------------------------------- IFSMgr's ring-0 file I/O
global _WkFileOpen, _WkFileSize, _WkFileRead, _WkFileClose

_WkFileOpen:
    push ebx
    push esi
    mov eax, 0D500h                 ; R0_OPENCREATFILE
    mov ebx, 0020h                  ; read only, deny write
    xor ecx, ecx                    ; attributes
    mov edx, 1                      ; open an existing file
    mov esi, [esp+12]
    VMMINT 00400032h                    ; IFSMgr_Ring0_FileIO
    jnc .done
    xor eax, eax
.done:
    pop esi
    pop ebx
    ret

_WkFileSize:
    push ebx
    mov eax, 0D800h                 ; R0_GETFILESIZE
    mov ebx, [esp+8]
    VMMINT 00400032h                    ; IFSMgr_Ring0_FileIO
    jnc .done
    xor eax, eax
.done:
    pop ebx
    ret

; WkFileRead(handle, position, buffer, bytes)
_WkFileRead:
    push ebx
    push esi
    mov eax, 0D600h                 ; R0_READFILE
    mov ebx, [esp+12]
    mov edx, [esp+16]
    mov esi, [esp+20]
    mov ecx, [esp+24]
    VMMINT 00400032h                    ; IFSMgr_Ring0_FileIO: EAX = the bytes read (ECX unchanged)
    jc .failed
    cmp eax, [esp+24]               ; at most the bytes asked (record 0008, section 3.4)
    jbe .done
    mov eax, [esp+24]
    jmp .done
.failed:
    xor eax, eax
.done:
    pop esi
    pop ebx
    ret

_WkFileClose:
    push ebx
    mov eax, 0D700h                 ; R0_CLOSEFILE
    mov ebx, [esp+8]
    VMMINT 00400032h                    ; IFSMgr_Ring0_FileIO
    pop ebx
    ret

; ------------------------------------------------ the file worker (0008)
global _WkPlatFileCall, _WkVmmCreateSemaphore, _WkVmmDestroySemaphore, _WkVmmWaitSemaphore, _WkVmmSignalSemaphoreNoSwitch
global _WkVwin32CreateRing0Thread, _WkPlatFileWorkerThunk
extern _WkPlatFileWorkerLoop

; WkPlatFileCall(call): one IFSMgr_Ring0_FileIO call with the registers of
; WK_FILE_CALL (EAX, EBX, ECX, EDX, ESI at offsets 0 to 16); EAX and ECX
; written back; returns the carry flag. The structure's address is read
; again from the stack after the call, which may change EDI.
_WkPlatFileCall:
    push ebx
    push esi
    push edi
    mov edi, [esp+16]
    mov eax, [edi]
    mov ebx, [edi+4]
    mov ecx, [edi+8]
    mov edx, [edi+12]
    mov esi, [edi+16]
    VMMINT 00400032h                    ; IFSMgr_Ring0_FileIO
    pushfd
    push eax
    mov edi, [esp+24]
    pop eax
    mov [edi], eax
    mov [edi+8], ecx
    popfd
    sbb eax, eax
    neg eax
    pop edi
    pop esi
    pop ebx
    ret

; Windows 95 and 98 DDK, IFSMGR.INC: the table's service 4Ch (record 0198, section 4).
VXDCALL _WkIfsVolFlush, 0040004Ch, 2    ; _VolFlush(volume, flags)

; WkPlatDosCall(call): one MS-DOS call by Exec_VxD_Int (VMM 0001:008Fh,
; interrupt 21h, the number pushed last and popped by the service), with
; EAX, EBX, ECX and EDX of WK_DOS_CALL (offsets 0 to 12); DS and ES are never
; loaded, as the service's page asks. EAX, ECX and EDX are written back and
; the carry flag returned. The caller's flags (the direction flag clear, as at
; any C call) and every register but EAX, ECX and EDX are restored; FS is
; switched round the call by SEH_OUT and SEH_LEAVE, as for VMMINT, whose
; SEH_LEAVE keeps the service's flags. Record 0186, section 4.4.
global _WkPlatDosCall
_WkPlatDosCall:
    pushfd
    push ebx
    push esi
    push edi
    push ebp
    mov edi, [esp+24]
    mov eax, [edi]
    mov ebx, [edi+4]
    mov ecx, [edi+8]
    mov edx, [edi+12]
    SEH_OUT
    FPGATE 0001008Fh                    ; record 0184: nested DOS execution runs VM code
    push dword 21h
    int 20h
    dd 0001008Fh                        ; Exec_VxD_Int
    SEH_LEAVE
    pushfd
    mov edi, [esp+28]
    mov [edi], eax
    mov [edi+8], ecx
    mov [edi+12], edx
    pop eax
    and eax, 1
    pop ebp
    pop edi
    pop esi
    pop ebx
    popfd
    ret

; WkVmmCreateSemaphore(tokens): the handle, or 0.
_WkVmmCreateSemaphore:
    mov ecx, [esp+4]
    VMMINT 00010025h                    ; Create_Semaphore: EAX = handle, carry on error
    jnc .done
    xor eax, eax
.done:
    ret

; WkVmmDestroySemaphore(handle)
_WkVmmDestroySemaphore:
    mov eax, [esp+4]
    VMMINT 00010026h                    ; Destroy_Semaphore
    ret

; WkVmmWaitSemaphore(handle, flags)
_WkVmmWaitSemaphore:
    mov eax, [esp+4]
    mov ecx, [esp+8]
    VMMINT 00010027h                    ; Wait_Semaphore
    ret

; WkVmmSignalSemaphoreNoSwitch(handle): no switch, the interrupt mask kept.
_WkVmmSignalSemaphoreNoSwitch:
    mov eax, [esp+4]
    VMMINT 00010131h                    ; Signal_Semaphore_No_Switch
    ret

; WkVwin32CreateRing0Thread(stack, start, argument, failed): EAX as the
; service gives it, 0 when the create is refused; failed 0 asks for a
; synchronous create (the page's ESI FALSE).
_WkVwin32CreateRing0Thread:
    push ebx
    push esi
    mov ecx, [esp+12]
    mov ebx, [esp+16]
    mov edx, [esp+20]
    mov esi, [esp+24]
    VMMINT 002A0013h                    ; _VWIN32_CreateRing0Thread, VWIN32's twentieth
    pop esi
    pop ebx
    ret

; Where the worker's thread starts: it never returns.
_WkPlatFileWorkerThunk:
    cld
    call _WkPlatFileWorkerLoop
.again:
    jmp .again

; Where the hang log's thread starts (record 0198): it never returns.
global _WkPlatHangThreadThunk
extern _WkPlatHangThreadLoop
_WkPlatHangThreadThunk:
    cld
    call _WkPlatHangThreadLoop
.again:
    jmp .again

; --------------------------------------------------------------- VPICD
global _WkVpicdVirtualize, _WkVpicdPhysEoi, _WkVpicdPhysicallyMask
global _WkVpicdPhysicallyUnmask, _WkVpicdForceDefaultBehavior, _WkVpicdHardwareThunk

_WkVpicdVirtualize:
    push edi
    mov edi, [esp+8]
    VMMINT 00030001h                    ; VPICD_Virtualize_IRQ: EAX = IRQ handle
    jnc .done
    xor eax, eax
.done:
    pop edi
    ret

_WkVpicdPhysEoi:
    mov eax, [esp+4]
    VMMINT 00030004h                    ; VPICD_Phys_EOI
    ret

_WkVpicdPhysicallyMask:
    mov eax, [esp+4]
    VMMINT 00030008h                    ; VPICD_Physically_Mask
    ret

_WkVpicdPhysicallyUnmask:
    mov eax, [esp+4]
    VMMINT 00030009h                    ; VPICD_Physically_Unmask
    ret

_WkVpicdForceDefaultBehavior:
    mov eax, [esp+4]
    VMMINT 00030011h                    ; VPICD_Force_Default_Behavior
    ret

; Entered by VPICD with interrupts masked, EAX the IRQ handle, EBX the VM,
; EDX the reference data. Carry clear: claimed; carry set: VPICD offers the
; interrupt to the line's next owner.
; Every register comes back as VPICD gave it; the answer is kept in a slot
; above the saved registers and read after they are restored.
_WkVpicdHardwareThunk:
    FSSEEN 3
    SEH_ENTER
    sub esp, 4
    pushad
    cld
    push edx
    call _WkIrqDispatch
    add esp, 4
    mov [esp+32], eax
    popad
    cmp dword [esp], 0
    lea esp, [esp+4]                ; keeps the flags of the compare
    SEH_LEAVE                       ; keeps them too
    je .not_ours
    clc
    ret
.not_ours:
    stc
    ret

; ------------------------------------- the segment of the chain (0007)
global _WkSehDescribe

; WkSehDescribe(selector, &limit, &access, &head): what the processor holds
; for the selector (LSL, LAR) and the first doubleword read through it, so
; that the segment is read back as it was made (design record 0007, section
; 4, step 2). Returns 0 when LSL or LAR refuses it. GS is put back.
_WkSehDescribe:
    push ebx
    xor eax, eax
    mov ecx, [esp+8]
    lsl edx, ecx
    jnz .done
    mov ebx, [esp+12]
    mov [ebx], edx
    lar edx, ecx
    jnz .done
    mov ebx, [esp+16]
    mov [ebx], edx
    push gs
    mov gs, cx
    mov edx, [gs:0]
    pop gs
    mov ebx, [esp+20]
    mov [ebx], edx
    inc eax
.done:
    pop ebx
    ret

; CONFIGMG's calls of stage 2's handlers (vxd_pnp.c): an entry of the VMM's
; that would reach C directly, given an assembly entry of its own so that
; the switch takes the ESP CONFIGMG called with as the base, before any C
; prologue; the cdecl arguments (five for the handlers, one for the
; gateway's removal at appy time) copied for the C routine.
global _WkSehConfigThunk, _WkSehEnumThunk, _WkSehAppyThunk, _WkSehFlatFs
extern _WkPnpConfigHandler, _WkPnpEnumHandler, _WkPnpAppyRemove
%macro CMTHUNK 3
%1:
    SEH_ENTER
    %rep %3
    push dword [esp+12+4*%3]        ; the last argument first: each push moves the next to the same place
    %endrep
    call %2
    add esp, 4*%3
    FPLEAVE
    SEH_LEAVE
    ret
%endmacro
CMTHUNK _WkSehConfigThunk, _WkPnpConfigHandler, 5
CMTHUNK _WkSehEnumThunk, _WkPnpEnumHandler, 5
CMTHUNK _WkSehAppyThunk, _WkPnpAppyRemove, 1
CMTHUNK media_config, _WkMediaConfig, 5
global _WkBiasAppyThunk
extern _WkBiasAppyRefresh
CMTHUNK _WkBiasAppyThunk, _WkBiasAppyRefresh, 1

; ------------------------------------------- faults (record 0007, step 7)
global _WkVmmInstallExceptionHandler, _WkVmmRemoveExceptionHandler, _WkSehFaultEntry
extern _WkSehFaultCore

; WkVmmInstallExceptionHandler(struc) and WkVmmRemoveExceptionHandler(struc):
; 1 done, 0 refused (the carry).
_WkVmmInstallExceptionHandler:
    push esi
    mov esi, [esp+8]
    VMMINT 000100EFh                ; Install_Exception_Handler: ESI = Exception_Handler_Struc
    sbb eax, eax
    inc eax
    pop esi
    ret

_WkVmmRemoveExceptionHandler:
    push esi
    mov esi, [esp+8]
    VMMINT 000100F0h                ; Remove_Exception_Handler
    sbb eax, eax
    inc eax
    pop esi
    ret

; VMM.INC BeginProc HOOK_PROC retail header, recognized by the debug
; VMM's Hook_VMM_Fault at object 12 +1fabh. VMM owns the previous pointer.
; The temporary return trampoline lets us tell a VMM range redirection
; from a downstream handler resolving a fault. The previous handler has
; its original ESP, registers and flags, and returns to its VMM caller.
; Pass the live CS and the VMM return word to check a direct trap frame.
; The #DB hook also passes DR6 to distinguish a step out of the range.
extern _WkSehFaultObserve, _WkSehFaultChained
%macro FAULT_HOOK 1
section .text align=4
    align 4
    jmp short %%entry
    jmp dword [%%previous]
%%entry:
global _WkVmmFaultHook%1
_WkVmmFaultHook%1:
    pushfd
    pushad
    cld
%if %1 = 1
    ; The CPU clears DR7.GD on #DB entry (Intel SDM Vol. 3, DR7).
    ; A debugger could set GD again before this hook, so chain before
    ; accessing DR6 if Test_Debug_Installed reports a debugger.
    call _WkVmmDebuggerPresent
    test eax, eax
    jnz %%chain
%endif
    xor eax, eax
%if %1 = 14
    mov eax, cr2
%endif
    lea edx, [esp+36]              ; key: the VMM call's return word
%if %1 = 1
    mov ecx, dr6
    push ecx
%else
    push dword 0
%endif
    xor ecx, ecx
    mov cx, cs
    push ecx
    push eax
    push strict dword %1
    push edx
    push ebp
    call _WkSehFaultObserve
    add esp, 24
%if %1 = 1 || %1 = 3 || %1 = 4
    test eax, eax
    jz %%chain
%if %1 = 1
    ; The CPU leaves BS and B0-B3 behind. Clear them on a claimed #DB
    ; so a later hook call does not mistake stale status for a step.
    mov ecx, dr6
    and ecx, ~0x400f
    mov dr6, ecx
%endif
    popad
    popfd
    ret
%%chain:
%endif
    popad
    popfd
    jmp dword [%%previous]
%%previous: dd 0
%endmacro
FAULT_HOOK 0
FAULT_HOOK 1
FAULT_HOOK 3
FAULT_HOOK 4
FAULT_HOOK 5
FAULT_HOOK 6
FAULT_HOOK 13
FAULT_HOOK 14

global _WkSehFaultReturn
_WkSehFaultReturn:
    lea esp, [esp-4]
    pushfd
    cli
    pushad
    cld
    lea eax, [esp+36]
    push eax
    call _WkSehFaultChained
    add esp, 4
    mov [esp+36], eax
    popad
    popfd
    ret

; KERNEL.DOC: Hook_VMM_Fault and Unhook_VMM_Fault take EAX and ESI.
%macro FAULT_SERVICE 2
global %1
%1:
    push esi
    mov eax, [esp+8]
    mov esi, [esp+12]
    VMMINT %2
    sbb eax, eax
    inc eax
    pop esi
    ret
%endmacro
FAULT_SERVICE _WkVmmHookFault, 00010081h
FAULT_SERVICE _WkVmmUnhookFault, 0001011Bh

global _WkVmmDebuggerPresent
_WkVmmDebuggerPresent:
    VMMINT 000100C1h                ; Test_Debug_Installed: ZF clear if attached
    setnz al
    movzx eax, al
    ret

; A range's handler (its stub pushed the range, then jumped here): the VMM
; enters it with the stack and every register as at the fault, and gives
; neither the fault's number nor its address (KERNEL.DOC). The context made
; from them, EIP 0, on the stack that faulted; WkSehFaultCore never returns.
; Nothing changes a flag before the PUSHFD (LEA, MOV).
FX_BYTES equ 2cch
_WkSehFaultEntry:
    lea esp, [esp-FX_BYTES]
    mov [esp+0b0h], eax
    mov [esp+0ach], ecx
    mov [esp+0a8h], edx
    mov [esp+0a4h], ebx
    mov [esp+0a0h], esi
    mov [esp+09ch], edi
    mov [esp+0b4h], ebp
    lea eax, [esp+FX_BYTES+4]       ; ESP at the fault: above the range the stub pushed
    mov [esp+0c4h], eax
    mov dword [esp+0b8h], 0
    pushfd
    pop eax
    mov [esp+0c0h], eax
    cld
    xor eax, eax
    mov ax, cs
    mov [esp+0bch], eax
    mov ax, ss
    mov [esp+0c8h], eax
    mov ax, ds
    mov [esp+098h], eax
    mov ax, es
    mov [esp+094h], eax
    mov ax, fs
    mov [esp+090h], eax
    mov ax, gs
    mov [esp+08ch], eax
    mov dword [esp], 10007h
    mov eax, [esp+FX_BYTES]         ; the range
    mov ecx, esp
    push eax
    push ecx
    call _WkSehFaultCore
.stop:
    jmp .stop

; WkSehFlatFs(): the flat data selector (DS's) in FS (vxd_plat.c's sehStop).
_WkSehFlatFs:
    mov eax, ds
    mov fs, ax
    ret

; Entered masked after checking the caller's IF and the PIT. STI's
; interrupt shadow reaches HLT so an interrupt cannot be lost between.
global _WkPlatHaltMasked
_WkPlatHaltMasked:
    pushfd
    sti
    hlt
    popfd
    ret

; ------------------------------------------------------ the stack switch
global _WkPlatSwitchStacks

; WkPlatSwitchStacks(&fromEsp, toEsp): save the callee-saved registers and
; the flags on the running stack, keep its ESP, resume the other one.
_WkPlatSwitchStacks:
    mov eax, [esp+4]
    mov edx, [esp+8]
    push ebp
    push ebx
    push esi
    push edi
    pushfd
    mov [eax], esp
    mov esp, edx
    popfd
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

%ifdef WK_FS_COUNT
; In the code section, as the C objects' data is (their .res.o), so that they
; are in the image's first object with the rest, not in an object of their own.
align 4
_WkFsEntries dd 0, 0, 0, 0
_WkFsOther dd 0, 0, 0, 0
_WkFsLast dd 0, 0, 0, 0
%endif

; VMM.H's Get_Cur_Thread_Handle gives EDI (the current thread).
global _WkVmmCurrentThread
_WkVmmCurrentThread:
    push edi
    VMMINT 00010108h
    mov eax, edi
    pop edi
    ret

; -------------------------------------------------- CPUID and CR4 (0042)
global _WkPlatCpuInfo

; WkPlatCpuInfo(info): the CPUID leaves and CR4 ExIsProcessorFeaturePresent
; answers from (record 0042, section 3.4), as five doublewords at [info]:
; leaf 1 EDX, leaf 1 ECX, leaf 80000001h EDX, CR4, Intel leaf 1 EAX; and
; leaf 1 EAX of any maker at [info+28] (record 0181, section 4.7).
; CPUID is read only when
; the ID flag of EFLAGS can be toggled, CR4 only on a processor with CPUID.
_WkPlatCpuInfo:
    push ebx
    push esi
    mov esi, [esp+12]           ; the WK_CPU_INFO
    xor eax, eax
    mov [esi], eax
    mov [esi+4], eax
    mov [esi+8], eax
    mov [esi+12], eax
    mov [esi+16], eax
    mov [esi+28], eax
    ; EFLAGS.ID toggled: the processor has CPUID if the bit takes.
    pushfd
    pop eax
    mov ecx, eax
    xor eax, 0x200000
    push eax
    popfd
    pushfd
    pop eax
    push ecx
    popfd
    xor eax, ecx
    test eax, 0x200000
    jz .done
    ; The maximum leaf, then leaf 1's EDX and ECX.
    xor eax, eax
    xor ecx, ecx
    cpuid
    cmp eax, 1
    jb .done
    cmp ebx, 'Genu'
    jne .leaf1
    cmp edx, 'ineI'
    jne .leaf1
    cmp ecx, 'ntel'
    jne .leaf1
    mov dword [esi+16], 1
.leaf1:
    mov eax, 1
    xor ecx, ecx
    cpuid
    mov [esi], edx
    mov [esi+4], ecx
    mov [esi+28], eax
    cmp dword [esi+16], 0
    je .extended
    mov [esi+16], eax
.extended:
    ; The extended leaf, where the processor has one.
    mov eax, 0x80000000
    xor ecx, ecx
    cpuid
    cmp eax, 0x80000001
    jb .cr4
    mov eax, 0x80000001
    xor ecx, ecx
    cpuid
    mov [esi+8], edx
.cr4:
    ; CR4 exists where leaf 1 reports one of the features it controls (VME,
    ; DE, PSE or PAE, EDX bits 1, 2, 3 and 6); a 486 with CPUID may have none,
    ; and MOV from CR4 there is an invalid opcode.
    test dword [esi], 4Eh
    jz .done
    mov eax, cr4
    mov [esi+12], eax
.done:
    pop esi
    pop ebx
    ret

; Windows 95 DDK VDMAD.INC and VDMAD.ASM service ABIs. Only the
; detected VMM 4.00 platform with VDMAD present reaches these thunks.
VXDCALL _WkCmQueryFreeDma, 00330013h, 5
global _WkVdmadVersion, _WkVdmadClaim, _WkVdmadRelease, _WkVdmadProgram, _WkVdmadCount
_WkVdmadVersion:
    VMMINT 00040000h
    movzx eax, ax
    ret

_WkVdmadClaim:
    push esi
    mov eax, [esp+8]
    xor esi, esi                       ; no VM callback or VM physical programming
    VMMINT 00040001h                    ; VDMAD_Virtualize_Channel
    jnc .owned
    xor eax, eax
.owned:
    pop esi
    ret

_WkVdmadRelease:
    mov eax, [esp+4]
    VMMINT 0004001Ah                    ; VDMAD_Unvirtualize_Channel
    ret

_WkVdmadProgram:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    mov eax, [ebp+8]
    VMMINT 00040018h                    ; VDMAD_Phys_Mask_Channel
    mov esi, [ebp+12]
    mov edx, [ebp+16]
    mov ecx, [ebp+20]
    mov ebx, 100h                       ; BH = already locked, BL = no VDMAD buffer
    VMMINT 00040003h                    ; VDMAD_Set_Region_Info
    VMMINT 00010003h                    ; Get_Sys_VM_Handle in EBX
    mov eax, [ebp+8]
    mov edx, [ebp+24]
    VMMINT 00040006h                    ; VDMAD_Set_Phys_State
    mov edx, [ebp+8]
    VMMINT 00040019h                    ; VDMAD_Phys_Unmask_Channel
    pop esi
    pop ebx
    pop ebp
    ret

_WkVdmadCount:
    push ebx
    mov eax, [esp+8]
    cmp dword [esp+12], 0
    je .count
    VMMINT 00040018h                    ; VDMAD_Phys_Mask_Channel
.count:
    VMMINT 00010003h                    ; Get_Sys_VM_Handle
    mov eax, [esp+8]
    VMMINT 0004001Ch                    ; VDMAD_Get_Phys_Count
    mov eax, ecx
    pop ebx
    ret

; CR0.EM remains readable on x86 processors without CPUID.
global _WkPlatFpuEmulated
_WkPlatFpuEmulated:
    mov eax, cr0
    shr eax, 2
    and eax, 1
    ret


; CPUID must report an x87 before this is called. CR0.EM says VMM has
; selected emulation, in which case leave the hardware alone. Clear TS
; temporarily without triggering the VMM's lazy-owner path.
global _WkPlatTestFdiv, _WkPlatReadTscLow
_WkPlatTestFdiv:
    pushfd
    cli
    xor eax, eax
    mov ecx, cr0
    test ecx, 4
    jnz .restore_flags
    ; Native exception mode avoids the Pentium no-wait IRQ13 window.
    mov edx, ecx
    and edx, ~8
    or edx, 20h
    mov cr0, edx
    sub esp, 120
    fnsave [esp]                        ; 108-byte protected-mode image
    fwait
    mov dword [esp+108], 4195835
    mov dword [esp+112], 3145727
    fild dword [esp+108]
    fidiv dword [esp+112]
    fimul dword [esp+112]
    fisubr dword [esp+108]
    fistp dword [esp+116]              ; affected residual rounds to 256
    fwait
    cmp dword [esp+116], 0
    setne al
    frstor [esp]
    add esp, 120
    mov cr0, ecx
.restore_flags:
    popfd
    ret

_WkPlatReadTscLow:
    rdtsc
    ret

; ------------------------------------- floating-point pairs (record 0184)
; Called with interrupts masked (vxd_fpu.c). WkPlatFpuTake(image, checkCr4):
; refused (80000000h) when CR0.EM is set, or CR4.OSFXSR when checkCr4;
; otherwise TS and NE as found are answered, TS is cleared and NE set, the
; live image is saved (FNSAVE, which raises nothing and initialises), and
; the caller gets FNINIT state with control word 027Fh.
global _WkPlatFpuTake, _WkPlatFpuGive, _WkPlatFpuTsSet, _WkPlatCurrentVm, _WkVmcpdVersion
_WkPlatFpuTake:
    mov ecx, cr0
    test ecx, 4
    jnz .refused
    cmp dword [esp+8], 0
    je .take
    mov eax, cr4
    test eax, 200h
    jnz .refused
.take:
    mov eax, ecx
    and eax, 28h                        ; TS and NE as found
    mov edx, ecx
    and edx, ~8
    or edx, 20h
    mov cr0, edx
    mov edx, [esp+4]
    fnsave [edx]
    fninit
    push dword 027Fh
    fldcw [esp]
    add esp, 4
    ret
.refused:
    mov eax, 80000000h
    ret

; WkPlatFpuGive(image, kept): the caller's registers dropped (FNINIT, so
; nothing is pending), the image loaded, TS and NE put back; no waiting
; instruction follows the load.
_WkPlatFpuGive:
    fninit
    mov edx, [esp+4]
    frstor [edx]
    mov ecx, cr0
    and ecx, ~28h
    mov eax, [esp+8]
    and eax, 28h
    or ecx, eax
    mov cr0, ecx
    ret

_WkPlatFpuTsSet:
    mov eax, cr0
    and eax, 8
    ret

_WkPlatCurrentVm:
    push ebx
    VMMINT 00010001h                    ; Get_Cur_VM_Handle: EBX
    mov eax, ebx
    pop ebx
    ret

_WkVmcpdVersion:                        ; (PULONG coprocessor): EAX the version
    VMMINT 00110000h                    ; VMCPD_Get_Version: AX, ECX
    and eax, 0FFFFh
    mov edx, [esp+4]
    mov [edx], ecx
    ret

; Switch counters (record 0184, section 4.2, item 7): each callback may
; change EAX to EDI and the flags (KERNEL.DOC, TaskSwitchCallback and
; ThreadSwitchCallback); these change only memory and the flags.
extern _WkFpuSwitches
global _WkPlatInstallSwitchCounters
vm_switched:
    inc dword [_WkFpuSwitches]
    cmp dword [_WkFpuDepth], 0
    je .done
    inc dword [_WkFpuSwitches+4]
.done:
    ret
thread_switched:
    inc dword [_WkFpuSwitches+8]
    cmp dword [_WkFpuDepth], 0
    je .done
    inc dword [_WkFpuSwitches+12]
.done:
    ret
_WkPlatInstallSwitchCounters:           ; (threads)
    push esi
    mov esi, vm_switched
    VMMINT 0001002Ah                    ; Call_When_Task_Switched
    cmp dword [esp+8], 0
    je .done
    mov esi, thread_switched
    VMMINT 00010104h                    ; Call_When_Thread_Switched (VMM 4.x)
.done:
    pop esi
    ret
