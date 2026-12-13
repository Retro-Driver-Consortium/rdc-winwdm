; RDCN95.SYS's VMM calls (design record 0151).
; Service numbers are from wkn95vmm.asm and kernel/vxd_plat.asm.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

; The native miniport has no private FS to switch out of. Pass the
; cdecl arguments to the VMM as in kernel/vxd_seh.inc's VXDCALL.
%macro VXDCALL 3
global %1
%1:
    %rep %3
    push dword [esp + 4*%3]
    %endrep
    int 20h
    dd %2
    lea esp, [esp + 4*%3]
    ret
%endmacro

VXDCALL _Wk95tRegOpenKey,       00010148h, 3
VXDCALL _Wk95tRegCloseKey,      00010149h, 1
VXDCALL _Wk95tRegQueryValueEx,  00010151h, 6

global _Wk95tVmmVersion, _Wk95tMilliseconds, _Wk95tCmos
global _Wk95tLock, _Wk95tUnlock, _Wk95tMultiply32

global _Wk95tDebugPort
_Wk95tDebugPort:
    mov ecx, [esp+4]
    mov dx, 0E9h
.next:
    mov al, [ecx]
    test al, al
    jz .done
    out dx, al
    inc ecx
    jmp .next
.done:
    ret

_Wk95tVmmVersion:
    int 20h
    dd 00010000h                    ; Get_VMM_Version: AH.AL
    movzx eax, ax
    ret

_Wk95tMilliseconds:
    int 20h
    dd 0001003Fh                    ; Get_System_Time: EAX
    ret

; Caller holds interrupts masked across the whole CMOS sample.
_Wk95tCmos:
    mov eax, [esp+4]
    out 70h, al
    in al, 71h
    movzx eax, al
    ret

_Wk95tLock:
    pushfd
    pop eax
    cli
    ret

_Wk95tUnlock:
    push dword [esp+4]
    popfd
    ret

_Wk95tMultiply32:
    mov eax, [esp+4]
    mul dword [esp+8]               ; MSVC x86 returns the product in EDX:EAX
    ret

; The file services use the Windows 95 DDK's VMM.INC register layout
; and the service ordinals used by retail NDIS.VXD (record 0151).
%macro VMM_SERVICE 1
    int 20h
    dd 00010000h + %1
%endmacro

%macro DOS_INT 0
    push 21h
    VMM_SERVICE 008Fh               ; Exec_VxD_Int consumes the interrupt number
%endmacro

; Stack offsets after pushad, before any local storage.
ARG1 equ 36
ARG2 equ 40
ARG3 equ 44
SAVED_EAX equ 28

DOS_CHUNK equ 0FFF0h
CB_CLIENT equ 08h
CLIENT_EBX equ 10h
CLIENT_EDX equ 14h
CLIENT_ECX equ 18h
CLIENT_EAX equ 1Ch
CLIENT_EFLAGS equ 2Ch
CLIENT_DS equ 3Ch
CLIENT_SIZE equ 6Ch
NEST_FRAME equ CLIENT_SIZE + 4      ; saved client state and temp linear address

global _Wk95tSystemInitState
global _Wk95tOpenFile, _Wk95tDosSeek, _Wk95tDosClose
global _Wk95tReadNested, _Wk95tReadVxdInt

_Wk95tSystemInitState:
    VMM_SERVICE 0111h               ; VMM_GetSystemInitState: EAX (95 DDK VMM.INC)
    ret

_Wk95tOpenFile:
    pushad
    mov edx, [esp+ARG1]
    mov edi, [esp+ARG2]
    VMM_SERVICE 00B8h               ; OpenFile
    jc vmm_failed
    mov edx, [esp+ARG3]
    mov [edx], eax
    jmp vmm_succeeded

_Wk95tDosSeek:
    pushad
    mov ebx, [esp+ARG1]
    mov eax, [esp+ARG2]
    add eax, 4200h
    xor ecx, ecx
    xor edx, edx
    DOS_INT
    jc vmm_failed
    shl edx, 16
    mov dx, ax
    mov ecx, [esp+ARG3]
    mov [ecx], edx
    jmp vmm_succeeded

_Wk95tDosClose:
    pushad
    mov ebx, [esp+ARG1]
    mov eax, 3E00h
    DOS_INT
    jmp vmm_succeeded

_Wk95tReadNested:
    pushad
    VMM_SERVICE 0001h               ; Get_Cur_VM_Handle
    mov ebp, [ebx+CB_CLIENT]
    push 0
    push DOS_CHUNK
    VMM_SERVICE 00A9h               ; _Allocate_Temp_V86_Data_Area
    add esp, 8
    test eax, eax
    jz vmm_failed                   ; caller may retry using flat DOS I/O

    push eax
    sub esp, CLIENT_SIZE
    mov edi, esp
    VMM_SERVICE 008Dh               ; Save_Client_State
    VMM_SERVICE 0082h               ; Begin_Nest_V86_Exec

    mov edi, [esp+NEST_FRAME+ARG2]
    mov ebx, [esp+NEST_FRAME+ARG3]
.next:
    test ebx, ebx
    jz .complete
    mov ecx, DOS_CHUNK
    cmp ebx, ecx
    jae .piece
    mov ecx, ebx
.piece:
    mov eax, [esp+CLIENT_SIZE]
    mov edx, eax
    shr eax, 4
    and edx, 0Fh
    mov [ebp+CLIENT_DS], ax
    mov [ebp+CLIENT_EDX], dx
    mov eax, [esp+NEST_FRAME+ARG1]
    mov [ebp+CLIENT_EBX], ax
    mov [ebp+CLIENT_ECX], cx
    mov word [ebp+CLIENT_EAX], 3F00h
    push ecx
    mov eax, 21h
    VMM_SERVICE 0084h               ; Exec_Int
    pop ecx
    test byte [ebp+CLIENT_EFLAGS], 1
    jnz .read_error
    cmp [ebp+CLIENT_EAX], cx
    jne .read_error

    mov esi, [esp+CLIENT_SIZE]
    sub ebx, ecx
    cld
    rep movsb
    jmp .next

.read_error:
    mov eax, 2
    jmp .cleanup
.complete:
    xor eax, eax
.cleanup:
    push eax
    VMM_SERVICE 00AAh               ; _Free_Temp_V86_Data_Area
    VMM_SERVICE 0086h               ; End_Nest_Exec
    lea esi, [esp+4]
    VMM_SERVICE 008Eh               ; Restore_Client_State
    pop eax
    add esp, NEST_FRAME
    jmp vmm_return

_Wk95tReadVxdInt:
    pushad
    mov esi, [esp+ARG2]
    mov edi, [esp+ARG3]
.next:
    test edi, edi
    jz vmm_succeeded
    mov ecx, DOS_CHUNK
    cmp edi, ecx
    jae .piece
    mov ecx, edi
.piece:
    mov ebx, [esp+ARG1]
    mov edx, esi
    mov eax, 3F00h
    push ecx
    DOS_INT
    pop ecx
    jc vmm_failed
    cmp eax, ecx
    jne vmm_failed
    add esi, eax
    sub edi, eax
    jmp .next

vmm_failed:
    mov eax, 1
    jmp vmm_return
vmm_succeeded:
    xor eax, eax
vmm_return:
    mov [esp+SAVED_EAX], eax
    cld
    popad
    ret
