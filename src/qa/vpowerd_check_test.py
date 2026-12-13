"""Run the VxDs' VPOWERD check, as assembled, against synthetic descriptors.

WKW120.VXD and WKN51.VXD call VPOWERD only where _WkW120VpowerdService
answers nonzero (docs/issues/0010). The check is cut out of
kernel/wkw120vxd.asm, its int 20h replaced by a call into a fake Get_DDB that
skips the service dword, assembled for i386 and run in a 32-bit user process.
Altered copies of the check must fail.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]

# The fake VMM and a caller that checks the preserved registers and stack.
HARNESS_ASM = r"""
bits 32
section .text
global _test_vmm, _test_call
extern _WkW120VpowerdService
extern _test_ddb, _test_device, _test_name, _test_service

; Get_DDB (VMM service 146h): AX the device id, EDI the name or zero,
; ECX the descriptor or zero. The return address points at the dword.
_test_vmm:
    push edx
    mov edx, [esp+4]
    add dword [esp+4], 4
    mov edx, [edx]
    mov [_test_service], edx
    movzx edx, ax
    mov [_test_device], edx
    mov [_test_name], edi
    mov ecx, [_test_ddb]
    pop edx
    ret

; test_call(service): EAX the answer, or -1 if EBX, ESI, EDI, EBP or ESP moved.
; The dword above the argument is a service no table holds, so a check that
; reads the wrong slot answers zero.
_test_call:
    push ebx
    push esi
    push edi
    push ebp
    mov ebx, 11111111h
    mov esi, 22222222h
    mov edi, 33333333h
    mov ebp, 44444444h
    push dword 0FFFFh
    push dword [esp+24]
    mov [saved_sp], esp
    call _WkW120VpowerdService
    cmp esp, [saved_sp]
    jne .bad
    add esp, 8
    cmp ebx, 11111111h
    jne .bad
    cmp esi, 22222222h
    jne .bad
    cmp edi, 33333333h
    jne .bad
    cmp ebp, 44444444h
    jne .bad
    jmp .out
.bad:
    mov esp, [saved_sp]
    add esp, 8
    mov eax, -1
.out:
    pop ebp
    pop edi
    pop esi
    pop ebx
    ret

section .bss
saved_sp: resd 1
"""

HARNESS_C = r"""
#include <stdio.h>
#include <string.h>

void *test_ddb __asm__("_test_ddb");
unsigned long test_device __asm__("_test_device");
unsigned long test_name __asm__("_test_name");
unsigned long test_service __asm__("_test_service");
int test_call(unsigned long service) __asm__("_test_call");

static unsigned char ddb[0x50];
static unsigned long table[16];
static int failures;

static void reset(const char *name, unsigned short flags, unsigned long size, unsigned long *services)
{
    memset(ddb, 0, sizeof(ddb));
    memcpy(ddb + 0x0c, name, 8);
    memcpy(ddb + 0x0a, &flags, 2);
    memcpy(ddb + 0x30, &services, 4);
    memcpy(ddb + 0x34, &size, 4);
    test_ddb = ddb;
}

static void expect(const char *what, unsigned long service, int answer)
{
    int got;
    test_device = test_name = test_service = 0xffffffffUL;
    got = test_call(service);
    if (test_device != 0x26 || test_name != 0 || test_service != 0x00010146UL) {
        printf("FAIL %s: Get_DDB asked as %lx/%lx/%lx\n", what, test_device, test_name, test_service);
        ++failures;
    }
    if (got < 0 || (got != 0) != answer) {
        printf("FAIL %s: answer %d\n", what, got);
        ++failures;
    }
}

int main(void)
{
    unsigned i;
    for (i = 0; i < 16; ++i) table[i] = 0x1000 + i;
    test_ddb = 0;
    expect("no VPOWERD", 0x0a, 0);
    expect("no VPOWERD, status", 0x0c, 0);
    reset("APM     ", 2, 14, table);
    expect("APM's descriptor", 0x0a, 0);
    reset("VPOWERD ", 0, 14, table);
    expect("not initialised", 0x0a, 0);
    reset("VPOWERD ", 1, 14, table);
    expect("only Sys_Critical_Init done", 0x0c, 0);
    reset("VPOWERD ", 2, 0x0c, table);
    expect("count equal to the status service", 0x0c, 0);
    expect("count above the registration service", 0x0a, 1);
    reset("VPOWERD ", 2, 0x0a, table);
    expect("count equal to the registration service", 0x0a, 0);
    reset("VPOWERD ", 2, 14, 0);
    expect("null table", 0x0a, 0);
    reset("VPOWERD ", 2, 14, table);
    table[0x0c] = 0;
    expect("null status slot", 0x0c, 0);
    expect("registration slot beside it", 0x0a, 1);
    table[0x0c] = 0x100c;
    reset("VPOWERD ", 3, 14, table);
    expect("both services", 0x0a, 1);
    expect("both services, status", 0x0c, 1);
    reset("VPOWERX ", 2, 14, table);
    expect("another name's second half", 0x0c, 0);
    reset("XPOWERD ", 2, 14, table);
    expect("another name's first half", 0x0c, 0);
    printf("vpowerd_check: %d failures\n", failures);
    return failures != 0;
}
"""

# Each altered copy with what must stop it: the case it fails, or SIGSEGV (-11).
ALTERED = (
    ("skip the name", "    cmp dword [ecx+0Ch], 'VPOW'   ; DDB_Name\n    jne .done\n", "", "FAIL another name's first half"),
    ("skip the name's second half", "    cmp dword [ecx+10h], 'ERD '\n    jne .done\n", "", "FAIL another name's second half"),
    ("skip the initialisation", "    test word [ecx+0Ah], 2        ; DDB_DEVICE_INIT_DONE in DDB_Flags\n    jz .done\n",
     "", "FAIL not initialised"),
    ("accept a count equal to the service", "    jbe .done\n    mov ecx, [ecx+30h]",
     "    jb .done\n    mov ecx, [ecx+30h]", "FAIL count equal to the status service"),
    ("skip the null table", "    mov ecx, [ecx+30h]           ; DDB_Service_Table_Ptr\n    test ecx, ecx\n    jz .done\n",
     "    mov ecx, [ecx+30h]           ; DDB_Service_Table_Ptr\n", -11),
    ("read the wrong argument", "    mov edx, [esp+4]              ; the service number",
     "    mov edx, [esp+8]              ; the service number", "FAIL count above the registration service"),
    ("leave EDI pushed", "    dd 00010146h                  ; Get_DDB returns ECX\n    pop edi\n",
     "    dd 00010146h                  ; Get_DDB returns ECX\n", -11),
    ("answer without clearing EAX", "    pop edi\n    xor eax, eax\n    test ecx, ecx", "    pop edi\n    test ecx, ecx", "FAIL no VPOWERD: answer"),
    ("ask for another device", "    mov eax, 26h                  ; VPOWERD_DEVICE_ID", "    mov eax, 27h", "FAIL no VPOWERD: Get_DDB asked as 27"),
)


def command(name, default):
    return shlex.split(os.environ.get(name, default))


def check_source(asm):
    start = asm.index("global _WkW120VpowerdService\n")
    end = asm.index("\n.done:\n    ret\n", start) + len("\n.done:\n    ret\n")
    body = asm[start:end]
    # One Get_DDB and the whole check: every test of the descriptor is in the slice.
    if (body.count("int 20h") != 1 or body.count("dd 00010146h") != 1 or body.count("setne al") != 1 or
            asm.count("global _WkW120VpowerdService\n") != 1):
        raise AssertionError("the VPOWERD check is not where the test cuts it out")
    return body


def run(args, cwd=None):
    return subprocess.run([str(a) for a in args], text=True, capture_output=True, cwd=cwd)


def build_and_run(root, body, label):
    code = re.sub(r"(?m)^(\s*)int 20h(?=\n\s+dd )", r"\1call _test_vmm", body)
    (root / "check.asm").write_text("bits 32\nsection .text\nextern _test_vmm\n" + code, encoding="ascii")
    nasm, cc = command("NASM", "nasm"), command("CC", "cc")
    for args in (nasm + ["-f", "elf32", root / "check.asm", "-o", root / "check.o"],
                 cc + ["-m32", "-no-pie", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                       root / "harness.c", root / "harness.o", root / "check.o", "-o", root / "check"]):
        result = run(args)
        if result.returncode:
            raise AssertionError(f"{label}: {shlex.join(map(str, args))}\n{result.stdout}{result.stderr}")
    return run([root / "check"], cwd=root)


def selftest():
    asm = (SRC / "kernel/wkw120vxd.asm").read_text(encoding="ascii")
    body = check_source(asm)
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        (root / "harness.c").write_text(HARNESS_C, encoding="ascii")
        (root / "harness.asm").write_text(HARNESS_ASM, encoding="ascii")
        result = run(command("NASM", "nasm") + ["-f", "elf32", root / "harness.asm", "-o", root / "harness.o"])
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        result = build_and_run(root, body, "control")
        if result.returncode:
            raise AssertionError("control:\n" + result.stdout + result.stderr)
        for label, old, new, expected in ALTERED:
            if body.count(old) != 1:
                raise AssertionError(f"{label}: original missing")
            result = build_and_run(root, body.replace(old, new), label)
            if isinstance(expected, int):
                caught = result.returncode == expected
            else:
                caught = result.returncode == 1 and result.stdout.startswith(expected)
            if not caught:
                raise AssertionError(f"{label}: expected {expected!r}, got exit {result.returncode}\n{result.stdout}")
    print(f"vpowerd_check: control passed, {len(ALTERED)} altered copies caught")


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        sys.exit("usage: vpowerd_check_test.py selftest")
    selftest()
