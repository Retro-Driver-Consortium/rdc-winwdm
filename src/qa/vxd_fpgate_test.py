"""Check the floating-point gate of the WINWDM images (design record 0184,
section 4.2, item 4).

Every int 20h in the files the WINWDM images link is either inside the
VMMINT and VXDCALL macros, which expand FPGATE before it, or directly preceded
by FPGATE naming the same service; the services marked free in
kernel/vxd_fpgate.inc are exactly the record's list; service numbers are
written so that the free marks match. The primitives keep the record's
order (FNSAVE then FNINIT at the save, FNINIT before FRSTOR at the restore),
and the semaphore signal takes the no-switch form inside a pair. A 32-bit
fixture assembled with NASM runs FPGATE down its open path, comparing every
register, ESP and EFLAGS, through a free service with a pair open, and down
its stop path, which must call WkFpuGateStop with the service number and
the caller's flags.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
KERNEL = SRC / "kernel"
# The WINWDM images' assembler sources (build_msvc.py's VMM group); not
# wkw120vxd.asm, which is WKW120.VXD's.
FILES = ("vxd.asm", "vxd_plat.asm", "vxd_plat31.asm", "vxd_shell.asm", "vxd_seh.inc")
# Record 0184, section 4.2, item 4: the free services.
FREE = {
    "00010000h", "00010001h", "00010003h", "00010108h", "0001003Fh", "0001000Eh",
    "00010012h", "0001003Ch", "0001003Eh", "00010131h", "00010061h", "00010106h",
    "000100C1h", "00010146h", "00010051h", "00010055h", "0001011Fh", "00010064h",
    "0001006Ch", "00400040h", "00400042h", "00030004h", "00030008h", "00030009h",
    "00040003h", "00040006h", "00040018h", "00040019h", "0004001Ch", "00050002h",
    "00050007h",
}
SERVICE = re.compile(r"^[0-9A-F]{8}h$")


# vmm_fpu_alter.py puts altered copies here, by file name.
OVERRIDES = {}


def read(name):
    if name in OVERRIDES:
        return OVERRIDES[name].replace("\r\n", "\n")
    return (KERNEL / name).read_text(encoding="ascii").replace("\r\n", "\n")


# Section 4.2, item 4: the C wrappers that fail inside a pair.
WRAPPERS = {
    "vxd_plat.c": ("WkPlatAllocate", "WkPlatAllocatePages", "WkPlatAllocateRegion", "WkPlatAllocatePage",
                   "WkPlatLockPages", "WkPlatCallerLock", "WkPlatAudioCallerLock", "WkPlatCallerLockGlobal"),
    "vxd_plat31.c": ("WkPlatMapFrames", "WkPlatRegOpenKey", "WkPlatRegCreateKey", "WkPlatRegFlushKey",
                     "WkPlatRegCloseKey", "WkPlatRegQueryValue", "WkPlatRegSetValue", "WkPlatRegDeleteValue",
                     "WkPlatRegDeleteKey", "WkPlatRegEnumKey", "WkPlatRegEnumValue"),
}


VMM_CALL = re.compile(r"WkVmm\w+\(|win3x\(|registryKeyCall\(|WkPlatReserve\(")


def check_wrappers(problems):
    for name, functions in WRAPPERS.items():
        text = read(name)
        for function in functions:
            match = re.search(r"\n\w[\w ]*\b%s\([^)]*\)\n\{\n(.*?)\n\}\n" % function, text, re.S)
            body = match.group(1) if match else ""
            # The test comes before the first call of the VMM.
            if "WK_FPU_OPEN()" not in body or VMM_CALL.search(body[:body.index("WK_FPU_OPEN()")]):
                problems.append("%s does not refuse inside a pair" % function)
    # The release paths MmUnlockPages reaches stay open inside a pair.
    for name, function in (("vxd_plat.c", "WkPlatTryUnlockPages"), ("vxd_plat.c", "WkPlatUnlockPages"),
                           ("vxd_plat31.c", "WkPlatUnmapFrames")):
        match = re.search(r"\n\w[\w ]*\b%s\([^)]*\)\n\{\n(.*?)\n\}\n" % function, read(name), re.S)
        if not match or "WK_FPU_OPEN()" in match.group(1):
            problems.append("%s refuses inside a pair" % function)
    for service in ("00010064h", "0001011Fh", "00010055h"):
        if service not in FREE:
            problems.append("the unlock path's service %s is not free" % service)


def code(line):
    """The line without its comment; a semicolon in a text begins none."""
    return re.match(r"(?:[^;'\"]|'[^']*'|\"[^\"]*\")*", line).group(0).strip()


def macro_bodies(text):
    bodies = {}
    for match in re.finditer(r"^%macro (\w+) \d+\n(.*?)^%endmacro", text, re.M | re.S):
        bodies[match.group(1)] = match.group(2)
    return bodies


def check_free(problems):
    gate = read("vxd_fpgate.inc")
    marked = set(re.findall(r"^%define FPFREE_([0-9A-Fa-f]{8}h)", gate, re.M))
    if marked != FREE:
        problems.append("free marks differ from record 0184: %s" % sorted(marked ^ FREE))
    allowed = (SRC.parent / "scripts/imports/winwdm.386.allow").read_text(encoding="ascii")
    for service in sorted(FREE):
        if "\nvxd-%s!%s" % (service[:4].lower(), service[4:8].lower()) not in allowed:
            problems.append("the free service %s is not in winwdm.386.allow" % service)
    body = macro_bodies(gate).get("FPGATE", "")
    lines = [code(line) for line in body.splitlines() if code(line)]
    want = ["%ifndef FPFREE_%1", "pushfd", "cmp dword [_WkFpuDepth], 0", "jne %%stop", "popfd",
            "jmp short %%go", "%%stop:", "popfd", "push dword %1", "call _WkFpuGateStop", "%%go:", "%endif"]
    if lines != want:
        problems.append("FPGATE is not the record's sequence: %s" % lines)


def check_macros(problems):
    bodies = macro_bodies(read("vxd_seh.inc"))
    for name, argument in (("VMMINT", "%1"), ("VXDCALL", "%2")):
        lines = [code(line) for line in bodies.get(name, "").splitlines() if code(line)]
        if "int 20h" not in lines:
            problems.append("%s has no int 20h" % name)
            continue
        at = lines.index("int 20h")
        if lines[at - 1] != "FPGATE " + argument or lines[at + 1] != "dd " + argument:
            problems.append("%s does not gate its int 20h" % name)


def number(text):
    """A NASM integer in its usual spellings, or None."""
    text = text.strip().lower().replace("_", "")
    for pattern, base in ((r"0x([0-9a-f]+)$", 16), (r"\$([0-9][0-9a-f]*)$", 16), (r"([0-9][0-9a-f]*)h$", 16),
                          (r"0h([0-9a-f]+)$", 16), (r"([0-9]+)d?$", 10)):
        match = re.match(pattern, text)
        if match:
            return int(match.group(1), base)
    return None


def data_bytes(text):
    """The bytes a db, dw or dd line of numbers lays down, or None."""
    match = re.match(r"d([bwd])\s+(.*)$", text)
    if not match:
        return None
    size = {"b": 1, "w": 2, "d": 4}[match.group(1)]
    out = b""
    for item in match.group(2).split(","):
        value = number(item)
        out += b"?" * size if value is None else (value & ((1 << 8 * size) - 1)).to_bytes(size, "little")
    return out


def check_spelling(problems):
    """A VMM service call is written "int 20h" on a line of its own, never
    otherwise: the checks below read that form only. One behind a label or a
    prefix, one of anything that is not a number, and one laid down as data
    are refused too."""
    for name in FILES:
        for at, line in enumerate(read(name).splitlines()):
            # A text in backquotes has escapes this reading does not follow.
            if "`" in line.split(";", 1)[0]:
                problems.append("%s:%d: a text in backquotes" % (name, at + 1))
            text = code(line).lower()
            match = re.search(r"\bint\s+(\S.*)$", re.sub(r"'[^']*'|\"[^\"]*\"", "''", text))
            if match and text != "int 20h" and number(match.group(1)) in (None, 0x20):
                problems.append("%s:%d: %s is not written int 20h" % (name, at + 1, text))
            body = re.sub(r"^[\w.$?@%]+:\s*", "", text)
            data = data_bytes(body)
            # An operand is a number, a name or a text; one worked out would
            # hide its bytes from this check.
            if data is not None and re.search(r"[-+*/&|^~<>()]", re.sub(r"'[^']*'|\"[^\"]*\"", "", body)):
                problems.append("%s:%d: a data operand to work out: %s" % (name, at + 1, body))
            if data and (b"\xcd\x20" in data or data[-1] == 0xCD):
                problems.append("%s:%d: an int written as data" % (name, at + 1))


# The entries of interrupts and time-outs, which come inside a pair and
# leave it open: they cannot make one (section 4.1).
INSIDE = ("_WkPlatOnTimeOut", "_WkPlatOnTick", "_WkIrqDispatch")


def check_returns(problems):
    """Section 4.2, item 3: FPLEAVE before the SEH_LEAVE of every other entry."""
    entries = 0
    for name in ("vxd.asm", "vxd_plat.asm", "vxd_shell.asm"):
        lines = [code(line) for line in read(name).splitlines() if code(line)]
        for at, line in enumerate(lines):
            if line != "SEH_ENTER":
                continue
            entries += 1
            end = lines.index("SEH_LEAVE", at)
            body = lines[at:end]
            if any("call " + routine in body for routine in INSIDE):
                continue
            if body[-1] != "FPLEAVE":
                label = [item for item in lines[:at] if item.endswith(":") or item.startswith("%macro")][-1]
                problems.append("%s: the entry %s returns without FPLEAVE" % (name, label.rstrip(":")))
    if entries != 9:
        problems.append("%d entries of the VMM's, not the nine known" % entries)
    body = [code(line) for line in macro_bodies(read("vxd_fpgate.inc")).get("FPLEAVE", "").splitlines() if code(line)]
    if body != ["pushfd", "cmp dword [_WkFpuDepth], 0", "je %%closed", "call _WkFpuReturnStop", "%%closed:", "popfd"]:
        problems.append("FPLEAVE is not the record's sequence: %s" % body)


def check_sites(problems):
    count = 0
    for name in FILES:
        lines = read(name).splitlines()
        inside = None
        for number, line in enumerate(lines):
            text = code(line)
            if text.startswith("%macro "):
                inside = text.split()[1]
            elif text.startswith("%endmacro"):
                inside = None
            for use in re.findall(r"^(?:VMMINT|FPGATE) (\S+)$|^VXDCALL \S+, (\S+), \d+$", text):
                service = use[0] or use[1]
                if not service.startswith("%") and not SERVICE.match(service):
                    problems.append("%s:%d: service %s not written as eight upper-case digits and h"
                                    % (name, number + 1, service))
            if text != "int 20h":
                continue
            count += 1
            if inside in ("VMMINT", "VXDCALL"):
                continue
            following = code(lines[number + 1]) if number + 1 < len(lines) else ""
            service = following[3:] if following.startswith("dd ") else None
            before = [code(item) for item in lines[:number] if code(item)]
            # Only the service's own stack arguments may come between the
            # gate and the call; the gate keeps ESP, so their offsets hold.
            while before and before[-1].startswith("push "):
                before.pop()
            if service in FREE:
                continue
            if not before or before[-1] != "FPGATE %s" % service:
                problems.append("%s:%d: int 20h of %s is not gated" % (name, number + 1, service))
    if count < 14:
        problems.append("fewer int 20h sites than the record's fourteen raw ones and the macros")


def body_of(text, label):
    start = text.index("\n%s:\n" % label)
    end = re.search(r"(\n\s*ret\n)(?!\.)", text[start:])    # past a local label's part
    return [code(line) for line in text[start:start + end.end()].splitlines() if code(line)]


TAKE = ["_WkPlatFpuTake:", "mov ecx, cr0", "test ecx, 4", "jnz .refused", "cmp dword [esp+8], 0", "je .take",
        "mov eax, cr4", "test eax, 200h", "jnz .refused", ".take:", "mov eax, ecx", "and eax, 28h", "mov edx, ecx",
        "and edx, ~8", "or edx, 20h", "mov cr0, edx", "mov edx, [esp+4]", "fnsave [edx]", "fninit", "push dword 027Fh",
        "fldcw [esp]", "add esp, 4", "ret", ".refused:", "mov eax, 80000000h", "ret"]
GIVE = ["_WkPlatFpuGive:", "fninit", "mov edx, [esp+4]", "frstor [edx]", "mov ecx, cr0", "and ecx, ~28h",
        "mov eax, [esp+8]", "and eax, 28h", "or ecx, eax", "mov cr0, ecx", "ret"]


def check_primitives(problems):
    plat = read("vxd_plat.asm")
    take = body_of(plat, "_WkPlatFpuTake")
    give = body_of(plat, "_WkPlatFpuGive")
    if not ("fnsave [edx]" in take and "fninit" in take and take.index("fnsave [edx]") < take.index("fninit")):
        problems.append("WkPlatFpuTake does not save before it initialises")
    if "mov cr0, edx" not in take or take.index("mov cr0, edx") > take.index("fnsave [edx]"):
        problems.append("WkPlatFpuTake does not clear TS before FNSAVE")
    if "test ecx, 4" not in take:
        problems.append("WkPlatFpuTake does not test CR0.EM")
    if not ("fninit" in give and "frstor [edx]" in give and give.index("fninit") < give.index("frstor [edx]")):
        problems.append("WkPlatFpuGive does not initialise before FRSTOR")
    after = give[give.index("frstor [edx]") + 1:] if "frstor [edx]" in give else []
    if any(item.startswith(("fwait", "wait", "f")) and not item.startswith("frstor") for item in after):
        problems.append("WkPlatFpuGive runs an FP instruction after FRSTOR")
    # The two are ring-0 code no host test runs: held to the reviewed text.
    if take != TAKE:
        problems.append("WkPlatFpuTake is not the record's sequence: %s" % take)
    if give != GIVE:
        problems.append("WkPlatFpuGive is not the record's sequence: %s" % give)
    signal = read("vxd.asm")
    start = signal.index("_WkSignalSemaphore:")
    part = signal[start:signal.index(".switching:", start)]
    if "cmp dword [_WkFpuNoSwitch], 0" not in part or "VMMINT 00010131h" not in part:
        problems.append("the semaphore signal has no no-switch form inside a pair")


FIXTURE = r"""
bits 32
section .text
%include "vxd_fpgate.inc"
global _start
extern stopService, stopFlags
_start:
    ; Open path, no pair: registers, ESP and the flags as they were.
    mov dword [_WkFpuDepth], 0
    call setup
    FPGATE 00010027h
    call compare
    call setup
    FPLEAVE
    call compare
    ; A free service with a pair open: passes.
    mov dword [_WkFpuDepth], 1
    call setup
    FPGATE 00010001h
    call compare
    ; The stop path: WkFpuGateStop with the service and the caller's flags.
    call setup
    FPGATE 00010027h
    mov ebx, 3                          ; the stop did not happen
    jmp quit
setup:
    pop dword [back]
    mov [esp_before], esp
    push dword 0CD7h                    ; CF PF AF ZF SF DF OF and bit 1
    popfd
    mov eax, 11111111h
    mov ebx, 22222222h
    mov ecx, 33333333h
    mov edx, 44444444h
    mov esi, 55555555h
    mov edi, 66666666h
    mov ebp, 77777777h
    jmp dword [back]
compare:
    pushfd
    pop dword [flags_after]
    cmp eax, 11111111h
    jne fail
    cmp ebp, 77777777h
    jne fail
    lea eax, [esp+4]                    ; ESP as it was before this call
    cmp eax, [esp_before]
    jne fail
    cmp ebx, 22222222h
    jne fail
    cmp ecx, 33333333h
    jne fail
    cmp edx, 44444444h
    jne fail
    cmp esi, 55555555h
    jne fail
    cmp edi, 66666666h
    jne fail
    mov eax, [flags_after]
    and eax, 0CD5h
    cmp eax, 0CD5h
    jne fail
    cld
    ret
fail:
    mov ebx, 1
quit:
    mov eax, 1
    int 80h
section .bss
esp_before resd 1
flags_after resd 1
back resd 1
"""

STUBS = r"""
bits 32
section .text
global _WkFpuGateStop, _WkFpuReturnStop, _WkFpuDepth
_WkFpuReturnStop:
    mov ebx, 1
    mov eax, 1
    int 80h
_WkFpuGateStop:
    pushfd
    pop eax
    and eax, 0CD5h
    mov ebx, 2
    cmp eax, 0CD5h
    jne .quit
    cmp dword [esp+4], 00010027h
    jne .quit
    mov ebx, 10                         ; stopped as the record says
.quit:
    cld
    mov eax, 1
    int 80h
section .data
_WkFpuDepth dd 0
"""


def run_fixture(problems):
    nasm = shutil.which("nasm")
    ld = shutil.which("ld")
    if not nasm or not ld:
        problems.append("nasm and ld are needed for the FPGATE fixture")
        return
    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        (folder / "fixture.asm").write_text(FIXTURE, encoding="ascii")
        (folder / "stubs.asm").write_text(STUBS, encoding="ascii")
        (folder / "vxd_fpgate.inc").write_text(read("vxd_fpgate.inc"), encoding="ascii")
        for name in ("fixture", "stubs"):
            subprocess.run([nasm, "-f", "elf32", "-I", str(folder) + "/", str(folder / (name + ".asm")),
                            "-o", str(folder / (name + ".o"))], check=True)
        subprocess.run([ld, "-m", "elf_i386", str(folder / "fixture.o"), str(folder / "stubs.o"),
                        "-o", str(folder / "fixture")], check=True)
        result = subprocess.run([str(folder / "fixture")], timeout=5)
        if result.returncode != 10:
            problems.append("FPGATE fixture: %s" % {1: "the open path changed a register, ESP or a flag",
                                                    2: "the stop had the wrong service or flags",
                                                    3: "a gated service passed with a pair open"}.get(
                                                        result.returncode, "exit %d" % result.returncode))


def problems_found():
    problems = []
    check_free(problems)
    check_macros(problems)
    check_spelling(problems)
    check_sites(problems)
    check_returns(problems)
    check_primitives(problems)
    check_wrappers(problems)
    return problems


def selftest():
    problems = []
    check_free(problems)
    check_macros(problems)
    check_spelling(problems)
    check_sites(problems)
    check_returns(problems)
    check_primitives(problems)
    check_wrappers(problems)
    if not OVERRIDES:
        run_fixture(problems)
    for problem in problems:
        print("vxd_fpgate_test: " + problem)
    if problems:
        sys.exit(1)
    print("vxd_fpgate_test: every service call gated or free, the free list the record's, "
          "the primitives' order kept, FPGATE's paths checked")


if __name__ == "__main__":
    selftest()
