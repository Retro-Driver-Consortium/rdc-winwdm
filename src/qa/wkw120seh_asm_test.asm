; Run the WKW120 wrappers in an i386 user process with a fake VMM.
; The runner substitutes a call for int 20h, keeping the service dword.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text

global _start, _test_vmm, _test_sti
global _WkW120VxdDeviceInit, _WkW120VxdKernel32
global _WkW600DestroyThread, _WkW120ThreadControl, _WkW120ThreadDrainEvent, _WkW120VxdInitComplete
global _WkW120ImageFreeHook, _WkW120LoadHook, _WkW120EntryAsked, _WkW120EntryCompleted
global _WkW120KmdfExit
global _WkW120HangMessage            ; record 0198, a stand-in
global _WkW120VxdSystemExit, _WkW120LogSaveEvent, _WkW120VxdControl, _WkW120LogInit, _WkLogWrite@4
global _WkW120SehInstall, _WkW120SehEnter, _WkW120SehLeave, _WkW120SehSelect
global _WkW120SehInstallHandler
global _WkW120SehOriginal, _WkW120SehTargets
extern _WkW120SehControl, _WkW120SehControlSlot, _WkW120SehThread
extern _WkW120SehHookDriver, _WkW120SehHookEnumerator, _WkW120SehThunks
extern _WkW120Descriptor
extern _WkW120SehEnable

_start:
    mov [initial_sp], esp
    mov ax, ds
    mov [thread_fs], ax
    xor eax, eax
    mov fs, ax
    mov eax, 1
    call [_WkW120Descriptor+18h]
    cmp dword [phase], 3
    jne bad_order
    call _WkW120SehControlSlot
    cmp eax, fake_ddb + 18h
    jne bad_ddb
    call _WkW120SehThread
    cmp eax, 0BEEFh
    jne bad_ddb

    mov eax, 22h
    mov ebx, 2
    mov ecx, 3
    mov edx, 4
    mov esi, 5
    mov edi, 6
    mov ebp, 7
    stc
    call _WkW120SehControl
    jnc bad_control
    cmp eax, 11
    jne bad_control
    cmp ebx, 12
    jne bad_control
    cmp ecx, 13
    jne bad_control
    cmp edx, 14
    jne bad_control
    cmp esi, 15
    jne bad_control
    cmp edi, 16
    jne bad_control
    cmp ebp, 17
    jne bad_control
    call check_restored

    call _WkW120SehHookDriver
    cmp eax, 1
    jne bad_hook
    call _WkW120SehHookEnumerator
    cmp eax, 1
    jne bad_hook
    push dword 44
    push dword 33
    push dword 0CAFEh
    push dword 11
    call [driver_hook]
    add esp, 16
    cmp eax, 99
    jne bad_hook
    push dword 44
    push dword 0CAFEh
    push dword 11
    call [enum_hook]
    add esp, 12
    cmp eax, 98
    jne bad_hook

    push dword 5
    push dword 4
    push dword 3
    push dword 2
    push dword 1
    call [_WkW120SehThunks]
    add esp, 20
    cmp eax, 12345678h
    jne bad_callback
    call check_restored
    cmp dword [entered], 2
    jne bad_scope
    cmp dword [left], 2
    jne bad_scope
    stc
    pushfd
    pop edx
    call _WkW120SehEnable
    cmp eax, edx
    jne bad_enable
    cmp dword [enabled], 1
    jne bad_enable
    xor ebx, ebx
    jmp finish

bad_enable:
    mov ebx, 19
    jmp finish

check_restored:
    mov ax, fs
    test ax, ax
    jnz bad_restore
    lea eax, [esp+4]
    cmp eax, [initial_sp]
    jne bad_restore
    ret

original_control:
    jnc bad_control
    cmp eax, 22h
    jne bad_control
    cmp ebx, 2
    jne bad_control
    cmp ecx, 3
    jne bad_control
    cmp edx, 4
    jne bad_control
    cmp esi, 5
    jne bad_control
    cmp edi, 6
    jne bad_control
    cmp ebp, 7
    jne bad_control
    mov ax, fs
    cmp ax, [thread_fs]
    jne bad_load
    mov eax, 11
    mov ebx, 12
    mov ecx, 13
    mov edx, 14
    mov esi, 15
    mov edi, 16
    mov ebp, 17
    stc
    ret

previous_driver:
    cmp dword [esp+12], 33
    jne bad_hook
    cmp dword [esp+16], 44
    jne bad_hook
    mov eax, 99
    jmp check_hook_args

previous_enum:
    cmp dword [esp+12], 44
    jne bad_hook
    mov eax, 98
check_hook_args:
    cmp dword [esp+4], 11
    jne bad_hook
    mov ecx, [_WkW120SehThunks]
    cmp [esp+8], ecx
    jne bad_hook
    ret

original_callback:
    mov ax, fs
    cmp ax, [thread_fs]
    jne bad_load
%assign arg 1
%rep 5
    cmp dword [esp+4*arg], arg
    jne bad_callback
%assign arg arg+1
%endrep
    mov eax, 12345678h
    ret

_WkW120SehEnter:
    cmp dword [esp+8], 0
    jne bad_scope
    movzx eax, word [thread_fs]
    cmp [esp+12], eax
    jne bad_load
    mov eax, [esp+4]
    mov dword [eax], 11223344h
    inc dword [entered]
    ret
_WkW120SehLeave:
    mov eax, [esp+4]
    cmp dword [eax], 11223344h
    jne bad_scope
    inc dword [left]
    clc                           ; must preserve the control procedure's carry
    ret
_WkW120SehSelect:
    cmp dword [esp+4], 0CAFEh
    jne bad_hook
    mov eax, [_WkW120SehThunks]
    ret
_WkW120VxdDeviceInit:
    cmp dword [phase], 1
    jne bad_order
    inc dword [phase]
_WkW120VxdKernel32:
    ret
_WkW120SehInstall:
    inc dword [phase]
    ret

_WkW120SehInstallHandler:
    cmp dword [phase], 2
    jne bad_order
    inc dword [phase]
    ret

_test_sti:
    pushfd
    inc dword [enabled]
    popfd
    ret

_test_vmm:
    mov edx, [esp]
    lea ecx, [edx+4]
    mov [esp], ecx
    cmp dword [edx], 00010199h
    je .load
    cmp dword [edx], 00010146h
    je .ddb
    cmp dword [edx], 00010108h
    je .thread
    cmp dword [edx], 00010090h
    jne bad_service
    cmp word [esi-8], 06EBh       ; short jump to the hook entry
    jne bad_hook
    cmp word [esi-6], 25FFh       ; absolute indirect jump through old slot
    jne bad_hook
    mov edx, [esi-4]
    cmp eax, 0033000Eh
    je .driver
    cmp eax, 0033000Fh
    jne bad_hook
    mov [enum_hook], esi
    mov dword [edx], previous_enum
    clc
    ret
.driver:
    mov [driver_hook], esi
    mov dword [edx], previous_driver
    clc
    ret
.load:
    mov fs, [thread_fs]
    xor eax, eax                 ; clobber the original carry and registers
    xor ebx, ebx
    xor esi, esi
    xor edi, edi
    xor ebp, ebp
    ret
.ddb:
    cmp eax, 4Bh
    jne bad_ddb
    test edi, edi
    jnz bad_ddb
    mov ecx, fake_ddb
    ret
.thread:
    mov edi, 0BEEFh
    ret

; The SEH tests must never reach these callbacks.
_WkW600DestroyThread:
_WkW120ThreadControl:
_WkW120ThreadDrainEvent:
_WkW120VxdInitComplete:
_WkW120ImageFreeHook:
_WkW120LoadHook:
_WkW120EntryAsked:
_WkW120EntryCompleted:
_WkW120KmdfExit:
_WkW120VxdSystemExit:
_WkW120LogSaveEvent:
_WkW120VxdControl:
    jmp bad_service

; The log of record 0198 is told of a message: nothing to do here.
_WkW120HangMessage:
    ret

; The log ring of record 0093: its start and its append take no part in
; the structured exception wrappers.
_WkW120LogInit:
    ret
_WkLogWrite@4:
    ret 4

%macro FAILURE 2
%1:
    mov ebx, %2
    jmp finish
%endmacro
FAILURE bad_service, 10
FAILURE bad_ddb, 11
FAILURE bad_load, 12
FAILURE bad_restore, 13
FAILURE bad_control, 14
FAILURE bad_hook, 15
FAILURE bad_callback, 16
FAILURE bad_scope, 17
FAILURE bad_order, 18
finish:
    mov eax, 1                    ; Linux i386 exit
    int 80h

section .data
thread_fs: dw 0
align 4
initial_sp: dd 0
entered: dd 0
left: dd 0
phase: dd 0
enabled: dd 0
driver_hook: dd 0
enum_hook: dd 0
fake_ddb: times 7 dd 0
_WkW120SehOriginal: dd original_control
_WkW120SehTargets: dd original_callback
