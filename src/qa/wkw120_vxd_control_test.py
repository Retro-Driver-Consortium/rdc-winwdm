"""Exercise the primary VxD's thread and shutdown controls through its descriptor."""

# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

from pathlib import Path
from subprocess import check_call, check_output
from tempfile import TemporaryDirectory


HARNESS = r"""
bits 32
section .text
global _start, _WkW120ThreadControl, _WkW600DestroyThread
extern _WkW120Descriptor, thread_drain_event, _WkW120ScheduleThreadDrain
global _test_schedule, _test_event_sti
global _WkW120ThreadDrainEvent
global _WkW120HangMessage
global _WkW120KmdfExit, _WkW120VxdSystemExit, _WkW120VxdInitComplete
%ifdef WK_W120_THREAD_TRACE
global _WkW120ThreadTrace
%endif

%macro control 1-2 0
    mov eax, %1
    mov edi, 0x25314
    mov ebx, 0x2468
    mov ecx, 0x1357
    mov edx, 0x5678
    mov esi, 0x3456
    mov ebp, 0x6543
    mov [saved_sp], esp
    std
    stc
    pushfd
    pop dword [saved_flags]
%if %2
    call thread_drain_event
%else
    call dword [_WkW120Descriptor + 24]
%endif
    pushfd
    pop dword [result_flags]
    cld
    cmp esp, [saved_sp]
    jne fail
    cmp eax, %1
    jne fail
    cmp edi, 0x25314
    jne fail
    cmp ebx, 0x2468
    jne fail
    cmp ecx, 0x1357
    jne fail
    cmp edx, 0x5678
    jne fail
    cmp esi, 0x3456
    jne fail
    cmp ebp, 0x6543
    jne fail
%if %2
    test dword [result_flags], 0x400
    jnz fail
    cmp byte [event_if], 1
    jne fail
%else
    cmp byte [installed], 0
    je %%native
    mov eax, [saved_flags]
    and eax, -2
    cmp eax, [result_flags]
    jne fail
    jmp %%done
%%native:
    test dword [result_flags], 0x401
    jnz fail
%%done:
%endif
%endmacro

_start:
    control 2                     ; Init_Complete clears DF for C
    cmp byte [init_calls], 1
    jne fail
    control 4                     ; Sys_VM_Terminate: a hang log point only
    control 32h                   ; Kernel32_Shutdown: a hang log point only
    cmp byte [hang_messages], 3   ; with Init_Complete's
    jne fail
    control 5                     ; System_Exit: KMDF, then log save
    cmp byte [shutdown_calls], 3
    jne fail
    mov byte [shutdown_calls], 0
    control 17h                   ; Device_Reboot_Notify: log save only
    cmp byte [shutdown_calls], 2
    jne fail

    control 0x1d
    control 0x1e
    control 0x1f
    control 0x22
    control 0x20
    cmp byte [legacy_count], 0
    jne fail
    control 0x21
    cmp byte [legacy_count], 1
    jne fail
    cmp byte [thread_count], 0
    jne fail

    mov byte [installed], 1
    control 0x20
    cmp byte [thread_count], 1
    jne fail
    cmp byte [legacy_count], 1
    jne fail
    control 0x21
    cmp byte [thread_count], 2
    jne fail
    cmp byte [legacy_count], 2
    jne fail
%ifdef WK_W120_THREAD_TRACE
    cmp byte [trace_count], 7
    jne fail
%endif
    mov esi, 0x3456
    call _WkW120ScheduleThreadDrain
    cmp eax, 0x9876
    jne fail
    cmp esi, 0x3456
    jne fail
    cmp byte [drain_count], 0
    jne fail
    control 0x22, 1
    cmp byte [schedule_count], 1
    jne fail
    cmp byte [drain_count], 1
    jne fail
    xor ebx, ebx
    jmp exit
fail:
    mov ebx, 1
exit:
    mov eax, 1
    int 0x80

_WkW120ThreadControl:
    pushfd
    pop eax
    test eax, 0x400
    jnz fail
    cmp dword [esp + 8], 0x25314
    jne fail
    xor eax, eax
    cmp byte [installed], 0
    je .return
    movzx eax, byte [thread_count]
    add eax, 0x20
    cmp dword [esp + 4], eax
    jne fail
    inc byte [thread_count]
    mov eax, 1
.return:
    xor ecx, ecx
    xor edx, edx
    ret

_WkW600DestroyThread:
    pushfd
    pop eax
    test eax, 0x400
    jnz fail
    cmp dword [esp + 4], 0x25314
    jne fail
    inc byte [legacy_count]
    ret

_WkW120KmdfExit:
    cmp byte [shutdown_calls], 0
    jne fail
    inc byte [shutdown_calls]
    jmp shutdown_return

_WkW120VxdSystemExit:
    add byte [shutdown_calls], 2
shutdown_return:
    pushfd
    pop eax
    test eax, 0x400
    jnz fail
    xor eax, eax
    xor ecx, ecx
    xor edx, edx
    ret

_WkW120HangMessage:                 ; record 0198: the message, DF clear
    pushfd
    pop eax
    test eax, 0x400
    jnz fail
    mov eax, [esp + 4]
    cmp eax, 2
    je .known
    cmp eax, 4
    je .known
    cmp eax, 5
    je .known
    cmp eax, 17h
    je .known
    cmp eax, 31h
    je .known
    cmp eax, 32h
    jne fail
.known:
    inc byte [hang_messages]
    xor eax, eax
    xor ecx, ecx
    xor edx, edx
    ret

_WkW120VxdInitComplete:
    pushfd
    pop eax
    test eax, 0x400
    jnz fail
    inc byte [init_calls]
    ret

_test_schedule:
    cmp esi, thread_drain_event
    jne fail
    test edx, edx
    jnz fail
    inc byte [schedule_count]
    mov esi, 0x9876
    ret

; User mode cannot change IF. Model STI at the return boundary.
_test_event_sti:
    mov byte [event_if], 1
    ret

_WkW120ThreadDrainEvent:
    pushfd
    pop eax
    test eax, 0x400
    jnz fail
    inc byte [drain_count]
    xor ecx, ecx
    xor edx, edx
    ret

%ifdef WK_W120_THREAD_TRACE
_WkW120ThreadTrace:
    pushfd
    pop eax
    test eax, 0x400
    jnz fail
    mov eax, [esp + 4]
    sub eax, 0x1d
    cmp eax, 4
    ja fail
    cmp dword [esp + 8], 0x25314
    jne fail
    mov eax, [esp + 12]
    cmp eax, [saved_flags]
    jne fail
    inc byte [trace_count]
    xor ecx, ecx
    xor edx, edx
    ret
%endif

section .bss
saved_sp: resd 1
saved_flags: resd 1
result_flags: resd 1
installed: resb 1
thread_count: resb 1
legacy_count: resb 1
drain_count: resb 1
schedule_count: resb 1
event_if: resb 1
trace_count: resb 1
shutdown_calls: resb 1
hang_messages: resb 1
init_calls: resb 1
"""


def undefined(path):
    return {row.split()[-1] for row in check_output(["nm", "-u", path], text=True).splitlines()}


def check_cm_thunks(primary, section):
    symbols = {}
    for line in check_output(["nm", "--defined-only", primary], text=True).splitlines():
        address, _, name = line.split()
        symbols[name] = int(address, 16)
    check_call(["objcopy", "--dump-section", f".text={section}", primary])
    code = section.read_bytes()
    for name, ordinal, count in (("Locate", 0x00330002, 3), ("Setup", 0x00330034, 2),
                                 ("Status", 0x00330036, 4), ("ReadValue", 0x0033003E, 7)):
        symbol = "_WkW120Cm" + name
        start = symbols[symbol]
        frame = bytes.fromhex("55 89 e5")  # push ebp; mov ebp, esp
        args = b"".join(bytes((0xFF, 0x75, 4 + 4 * index)) for index in range(count, 0, -1))
        service = bytes.fromhex("cd 20") + ordinal.to_bytes(4, "little")
        restore = bytes((0x8D, 0x64, 0x24, 4 * count, 0x5D, 0xC3))  # lea esp; pop ebp; ret
        expected = frame + args + service + restore
        assert code[start:start + len(expected)] == expected, symbol


def selftest():
    source = Path(__file__).resolve().parents[1] / "kernel" / "wkw120vxd.asm"
    callbacks = {"_WkW120ThreadControl", "_WkW600DestroyThread",
                 "_WkW120ThreadDrainEvent", "_WkW120ThreadTrace"}
    shutdown = {"_WkW120KmdfExit", "_WkW120VxdSystemExit"}
    handled = callbacks | shutdown | {"_test_schedule", "_test_event_sti", "_WkW120VxdInitComplete",
                                         "_WkW120HangMessage"}
    trace = ["-DWK_W120_THREAD_TRACE"]
    with TemporaryDirectory() as directory:
        root = Path(directory)
        primary = root / "primary.o"
        code = source.read_text(encoding="ascii")
        schedule = "    mov esi, thread_drain_event\n    int 20h\n    dd 0001000Eh"
        assert code.count(schedule) == 1
        code = code.replace(schedule, "    mov esi, thread_drain_event\n    call _test_schedule")
        start = code.index("thread_drain_event:\n")
        end = code.index("\n    ret\n", start)
        code = code[:start] + code[start:end].replace("    sti", "    call _test_event_sti") + code[end:]
        model = root / "primary.asm"
        model.write_text("extern _test_schedule, _test_event_sti\n" + code, encoding="ascii")
        for defines in ([], trace):
            check_call(["nasm", "-f", "elf32", *defines, model, "-o", primary])
            check_cm_thunks(primary, root / "text.bin")
            assert ("_WkW120ThreadTrace" in undefined(primary)) == bool(defines)
            check_call(["objcopy", "--globalize-symbol=thread_drain_event", primary])
            stubs = ["section .text"]
            for name in sorted(undefined(primary) - handled):
                stubs.extend([f"global {name}", f"{name}: jmp fail"])
            harness = root / "harness.asm"
            harness.write_text(HARNESS + "\n".join(stubs) + "\n", encoding="ascii")
            harness_obj, test = root / "harness.o", root / "control-test"
            check_call(["nasm", "-f", "elf32", *defines, harness, "-o", harness_obj])
            check_call(["ld", "-m", "elf_i386", "-o", test, harness_obj, primary])
            check_call([test])
    print("wkw120_vxd_control_test: x86 init, shutdown, legacy, qualified, drain and trace callbacks and CONFIGMG thunks passed")


if __name__ == "__main__":
    selftest()
