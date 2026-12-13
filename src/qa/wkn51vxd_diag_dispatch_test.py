"""Check the WKN51 DDB's W32_DEVICEIOCONTROL register contract."""

# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

from pathlib import Path
from subprocess import check_call, check_output
from tempfile import TemporaryDirectory

HARNESS = r"""
bits 32
section .text
global _start, _WkN51VxdControl, _WkN51ProbeTrace
extern _WkW120Descriptor

_start:
    mov eax, 23h
    mov ebx, 11h
    mov ecx, 22h
    mov edx, 33h
    mov esi, params
    mov edi, 55h
    mov ebp, 66h
    mov [saved_sp], esp
    std
    stc
    call dword [_WkW120Descriptor + 24]
    jc fail
    cmp esp, [saved_sp]
    jne fail
    cmp eax, 122                  ; Win32 status, through the saved EAX
    jne fail
    cmp ebx, 11h
    jne fail
    cmp ecx, 22h
    jne fail
    cmp edx, 33h
    jne fail
    cmp esi, params
    jne fail
    cmp edi, 55h
    jne fail
    cmp ebp, 66h
    jne fail
    cmp byte [called], 1
    jne fail
    xor ebx, ebx
    jmp exit
fail:
    mov ebx, 1
exit:
    mov eax, 1
    int 80h

_WkN51ProbeTrace:
    cmp dword [esp+4], 23h
    jne fail
    ret

_WkN51VxdControl:
    cmp dword [esp+4], params     ; VWIN32.H DIOCParams arrives in ESI
    jne fail
    pushfd
    pop eax
    test eax, 400h                ; C enters with DF clear
    jnz fail
    inc byte [called]
    mov eax, 122
    xor ecx, ecx
    xor edx, edx
    ret

section .bss
saved_sp: resd 1
params: resd 12
called: resb 1
"""


def selftest():
    source = Path(__file__).resolve().parents[1] / "kernel" / "wkw120vxd.asm"
    with TemporaryDirectory() as directory:
        root = Path(directory)
        descriptor, stub = root / "wkn51.o", root / "stub.o"
        harness, program = root / "test.asm", root / "test"
        for defines, has_control in (
            ([], True),
            (["-DWK_N51_VXD_TEST"], False),
            (["-DWK_N51_VXD_TEST", "-DWK_N51_DIAG_TEST"], True),
        ):
            check_call(["nasm", "-f", "elf32", "-DWK_N51_VXD", *defines, source, "-o", descriptor])
            externs = {line.split()[-1] for line in check_output(["nm", "-u", descriptor], text=True).splitlines()}
            assert ("_WkN51VxdControl" in externs) == has_control
        stubs = ["section .text"]
        for name in sorted(externs - {"_WkN51VxdControl", "_WkN51ProbeTrace"}):
            stubs.extend([f"global {name}", f"{name}: jmp fail"])
        text = HARNESS + "\n".join(stubs) + "\n"
        harness.write_bytes(text.replace("\n", "\r\n").encode("ascii"))
        check_call(["nasm", "-f", "elf32", harness, "-o", stub])
        check_call(["ld", "-m", "elf_i386", "-o", program, stub, descriptor])
        check_call([program])
    print("wkn51vxd_diag_dispatch_test: DDB dispatch passed")


if __name__ == "__main__":
    selftest()
