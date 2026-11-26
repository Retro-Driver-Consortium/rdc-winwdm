; Stage 2 of the VMM backend (design record 0004): the Windows 95
; platform's thunks to the VMM and its VxDs. Service numbers are those of
; the Windows 98 SE DDK's tables with only WIN40SERVICES defined (CONFIGMG's
; within version 4.0), each named beside its call.
;
; The cdecl services are reached by a VxDJmp (int 20h with the jump bit,
; 8000h, in the service dword): the dynamic link turns it into a jump, so
; the C caller's own return address and arguments are the service's and the
; C prototypes of vxd_host.h and vxd_vmm.h map onto them one to one.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

%macro VXDJMP 2
global %1
%1:
    int 20h
    dd %2 | 8000h
%endmacro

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
VXDJMP _WkVmmHeapAllocate,     0001004Fh    ; _HeapAllocate(bytes, flags)
VXDJMP _WkVmmHeapFree,         00010051h    ; _HeapFree(address, flags)
VXDJMP _WkVmmPageFree,         00010055h    ; _PageFree(handle, flags)
VXDJMP _WkVmmCopyPageTable,    00010061h    ; _CopyPageTable(page, count, buffer, flags)
VXDJMP _WkVmmMapPhysToLinear,  0001006Ch    ; _MapPhysToLinear(physical, bytes, flags)
VXDJMP _WkVmmLinPageLock,      00010063h    ; _LinPageLock(page, count, flags)
VXDJMP _WkVmmLinPageUnLock,    00010064h    ; _LinPageUnLock(page, count, flags)
VXDJMP _WkVmmPageReserve,      0001011Dh    ; _PageReserve(page, count, flags)
VXDJMP _WkVmmPageDecommit,     0001011Fh    ; _PageDecommit(page, count, flags)
VXDJMP _WkVmmPageCommitPhys,   00010128h    ; _PageCommitPhys(page, count, physical page, flags)
VXDJMP _WkVmmRegOpenKey,       00010148h    ; _RegOpenKey
VXDJMP _WkVmmRegCloseKey,      00010149h    ; _RegCloseKey
VXDJMP _WkVmmRegCreateKey,     0001014Ah    ; _RegCreateKey
VXDJMP _WkVmmRegDeleteKey,     0001014Bh    ; _RegDeleteKey
VXDJMP _WkVmmRegEnumKey,       0001014Ch    ; _RegEnumKey
VXDJMP _WkVmmRegDeleteValue,   0001014Fh    ; _RegDeleteValue
VXDJMP _WkVmmRegEnumValue,     00010150h    ; _RegEnumValue
VXDJMP _WkVmmRegQueryValueEx,  00010151h    ; _RegQueryValueEx
VXDJMP _WkVmmRegSetValueEx,    00010152h    ; _RegSetValueEx
VXDJMP _WkVmmAllocateGdtSelector, 00010076h ; _Allocate_GDT_Selector(DescDWORD1, DescDWORD2, flags)
VXDJMP _WkVmmFreeGdtSelector,  00010077h    ; _Free_GDT_Selector(selector, flags)

; ------------------------------------------------------- CONFIGMG, cdecl
VXDJMP _WkCmLocateDevNode,       00330002h  ; _CONFIGMG_Locate_DevNode
VXDJMP _WkCmGetParent,           00330003h  ; _CONFIGMG_Get_Parent
VXDJMP _WkCmGetChild,            00330004h  ; _CONFIGMG_Get_Child
VXDJMP _WkCmGetSibling,          00330005h  ; _CONFIGMG_Get_Sibling
VXDJMP _WkCmGetDeviceID,         00330007h  ; _CONFIGMG_Get_Device_ID
VXDJMP _WkCmCreateDevNode,       0033000Bh  ; _CONFIGMG_Create_DevNode
VXDJMP _WkCmQueryRemoveSubTree,  0033000Ch  ; _CONFIGMG_Query_Remove_SubTree
VXDJMP _WkCmRemoveSubTree,       0033000Dh  ; _CONFIGMG_Remove_SubTree
VXDJMP _WkCmRegisterDeviceDriver, 0033000Eh ; _CONFIGMG_Register_Device_Driver
VXDJMP _WkCmRegisterEnumerator,  0033000Fh  ; _CONFIGMG_Register_Enumerator
VXDJMP _WkCmReenumerateDevNode,  00330033h  ; _CONFIGMG_Reenumerate_DevNode
VXDJMP _WkCmSetupDevNode,        00330034h  ; _CONFIGMG_Setup_DevNode
VXDJMP _WkCmGetDevNodeStatus,    00330036h  ; _CONFIGMG_Get_DevNode_Status
VXDJMP _WkCmGetAllocLogConf,     0033003Bh  ; _CONFIGMG_Get_Alloc_Log_Conf
VXDJMP _WkCmGetDevNodeKey,       0033003Dh  ; _CONFIGMG_Get_DevNode_Key
VXDJMP _WkCmReadRegistryValue,   0033003Eh  ; _CONFIGMG_Read_Registry_Value
VXDJMP _WkCmWriteRegistryValue,  0033003Fh  ; _CONFIGMG_Write_Registry_Value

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
    push dword [ebp+36]             ; flags
    push dword [ebp+32]             ; physical address output
    push dword [ebp+28]             ; maximum physical page
    push dword [ebp+24]             ; minimum physical page
    push dword [ebp+20]             ; alignment mask
    push dword [ebp+16]             ; VM handle
    push dword [ebp+12]             ; type
    push dword [ebp+8]              ; pages
    int 20h
    dd 00010053h                    ; _PageAllocate
    add esp, 32
    mov ecx, [ebp+40]
    mov [ecx], eax                  ; handle for _PageFree
    test eax, eax
    jz .done
    mov eax, edx                    ; linear address
.done:
    pop ebp
    ret

_WkVmmSystemTime:
    int 20h
    dd 0001003Fh                    ; Get_System_Time: EAX = milliseconds
    ret

; WkVmmScheduleEvent(void): the stage-2 pass's global event; handle or 0.
_WkVmmScheduleEvent:
    push esi
    mov esi, event_thunk
    xor edx, edx
    int 20h
    dd 0001000Eh                    ; Schedule_Global_Event: ESI = handle
    mov eax, esi
    pop esi
    ret

_WkVmmCancelEvent:
    push esi
    mov esi, [esp+8]
    int 20h
    dd 00010012h                    ; Cancel_Global_Event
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
    int 20h
    dd 0001003Ch                    ; Set_Global_Time_Out: ESI = handle
    mov eax, esi
    pop esi
    ret

_WkVmmCancelTimeOut:
    push esi
    mov esi, [esp+8]
    int 20h
    dd 0001003Eh                    ; Cancel_Time_Out
    pop esi
    ret

; Init-time only: EDX = the Windows folder.
_WkVmmConfigDirectory:
    int 20h
    dd 000100B7h                    ; Get_Config_Directory
    mov eax, edx
    ret

; WkVmmGetVersion(void): AH.AL, the VMM's version (service 0, in every VMM's
; table: VMM.H "MUST REMAIN SERVICE 0"; it uses EAX, ECX and EDX, as VXDWRAPS.H
; touches them).
_WkVmmGetVersion:
    int 20h
    dd 00010000h                    ; Get_VMM_Version
    movzx eax, ax
    ret

; WkVmmGetDdb(name): the DDB of the VxD of that 8-character name, or 0.
; A VMM 4.0 service: the caller checks the version first.
_WkVmmGetDdb:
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

event_thunk:
    FSSEEN 0
    pushad
    cld
    call _WkPlatOnEvent
    popad
    ret

timeout_thunk:
    FSSEEN 1
    pushad
    cld
    call _WkPlatOnTimeOut
    popad
    ret

tick_thunk:
    FSSEEN 2
    pushad
    cld
    call _WkPlatOnTick
    popad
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
    int 20h
    dd 00400032h                    ; IFSMgr_Ring0_FileIO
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
    int 20h
    dd 00400032h                    ; IFSMgr_Ring0_FileIO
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
    int 20h
    dd 00400032h                    ; IFSMgr_Ring0_FileIO: ECX = the bytes read
    mov eax, ecx
    jnc .done
    xor eax, eax
.done:
    pop esi
    pop ebx
    ret

_WkFileClose:
    push ebx
    mov eax, 0D700h                 ; R0_CLOSEFILE
    mov ebx, [esp+8]
    int 20h
    dd 00400032h                    ; IFSMgr_Ring0_FileIO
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
    int 20h
    dd 00400032h                    ; IFSMgr_Ring0_FileIO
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

; WkVmmCreateSemaphore(tokens): the handle, or 0.
_WkVmmCreateSemaphore:
    mov ecx, [esp+4]
    int 20h
    dd 00010025h                    ; Create_Semaphore: EAX = handle, carry on error
    jnc .done
    xor eax, eax
.done:
    ret

; WkVmmDestroySemaphore(handle)
_WkVmmDestroySemaphore:
    mov eax, [esp+4]
    int 20h
    dd 00010026h                    ; Destroy_Semaphore
    ret

; WkVmmWaitSemaphore(handle, flags)
_WkVmmWaitSemaphore:
    mov eax, [esp+4]
    mov ecx, [esp+8]
    int 20h
    dd 00010027h                    ; Wait_Semaphore
    ret

; WkVmmSignalSemaphoreNoSwitch(handle): no switch, the interrupt mask kept.
_WkVmmSignalSemaphoreNoSwitch:
    mov eax, [esp+4]
    int 20h
    dd 00010131h                    ; Signal_Semaphore_No_Switch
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
    int 20h
    dd 002A0013h                    ; _VWIN32_CreateRing0Thread, VWIN32's twentieth
    pop esi
    pop ebx
    ret

; Where the worker's thread starts: it never returns.
_WkPlatFileWorkerThunk:
    cld
    call _WkPlatFileWorkerLoop
.again:
    jmp .again

; --------------------------------------------------------------- VPICD
global _WkVpicdVirtualize, _WkVpicdPhysEoi, _WkVpicdPhysicallyMask
global _WkVpicdPhysicallyUnmask, _WkVpicdForceDefaultBehavior, _WkVpicdHardwareThunk

_WkVpicdVirtualize:
    push edi
    mov edi, [esp+8]
    int 20h
    dd 00030001h                    ; VPICD_Virtualize_IRQ: EAX = IRQ handle
    jnc .done
    xor eax, eax
.done:
    pop edi
    ret

_WkVpicdPhysEoi:
    mov eax, [esp+4]
    int 20h
    dd 00030004h                    ; VPICD_Phys_EOI
    ret

_WkVpicdPhysicallyMask:
    mov eax, [esp+4]
    int 20h
    dd 00030008h                    ; VPICD_Physically_Mask
    ret

_WkVpicdPhysicallyUnmask:
    mov eax, [esp+4]
    int 20h
    dd 00030009h                    ; VPICD_Physically_Unmask
    ret

_WkVpicdForceDefaultBehavior:
    mov eax, [esp+4]
    int 20h
    dd 00030011h                    ; VPICD_Force_Default_Behavior
    ret

; Entered by VPICD with interrupts masked, EAX the IRQ handle, EBX the VM,
; EDX the reference data. Carry clear: claimed; carry set: VPICD offers the
; interrupt to the line's next owner.
; Every register comes back as VPICD gave it; the answer is kept in a slot
; above the saved registers and read after they are restored.
_WkVpicdHardwareThunk:
    FSSEEN 3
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
