"""Check compiler and linked code for instructions outside the 386/387 baseline.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import re
import shutil
import struct
import subprocess


OBJDUMP = "i686-w64-mingw32-objdump"
WPA_IMAGES = {"wkwpasvc.exe", "wkwpa.exe", "wpacheck.exe"}
INSTRUCTION = re.compile(r"^\s*[0-9a-f]+:\s+(.*?)\s*$")
PREFIXES = set("addr16 data16 cs ds es fs gs ss lock rep repe repne repz repnz".split())
CONDITIONS = "a ae b be c e g ge l le na nae nb nbe nc ne ng nge nl nle no np ns nz o p pe po s z".split()
I386 = set("""
    aaa aad aam aas adc add and arpl bound bsf bsr bt btc btr bts call callf
    cbw cdq clc cld cli clts cmc cmp cmps cmpsb cmpsd cmpsw cwd cwde daa das
    dec div enter hlt idiv imul in inc ins insb insd insw int int1 int3 into
    iret iretd jcxz jecxz jmp jmpf lahf lar lds lea leave les lfs lgdt lgs
    lidt lldt lmsw lods lodsb lodsd lodsw loop loope loopne loopnz loopz lsl
    lss ltr mov movs movsb movsd movsw movsx movzx mul neg nop not or out
    outs outsb outsd outsw pop popa popad popf popfd push pusha pushad pushf
    pushfd rcl rcr ret retf rol ror sahf sal sar sbb scas scasb scasd scasw
    sgdt shl shld shr shrd sidt sldt smsw stc std sti stos stosb stosd stosw
    str sub test verr verw wait xchg xlat xlatb xor
    f2xm1 fabs fadd faddp fbld fbstp fchs fclex fcom fcomp fcompp fcos fdecstp
    fdiv fdivp fdivr fdivrp ffree fiadd ficom ficomp fidiv fidivr fild fimul
    fincstp finit fist fistp fisub fisubr fld fld1 fldcw fldenv fldl2e fldl2t
    fldlg2 fldln2 fldpi fldz fmul fmulp fnclex fninit fnop fnsave fnstcw
    fnstenv fnstsw fpatan fprem fprem1 fptan frndint frstor fsave fscale
    fsin fsincos fsqrt fst fstcw fstenv fstp fstsw fsub fsubp fsubr fsubrp
    ftst fucom fucomp fucompp fwait fxam fxch fxtract fyl2x fyl2xp1
""".split())
I386.update(prefix + cc for prefix in ("j", "set") for cc in CONDITIONS)
LATER_REGISTER = re.compile(r"\b(?:[xyz]mm\d+|mm[0-7]|cr[4-9])\b")


STACK_SUB = re.compile(
    r"(?:esp,\s*(0x[0-9a-f]+|[0-9]+)|\$(0x[0-9a-f]+|[0-9]+),\s*%esp)"
)


def violations(output, check_stack=False):
    """Yield unsupported instructions and, for WPA images, unprobed frames."""
    member = ""
    for line in output.splitlines():
        if "file format" in line:
            member = line.split(":")[0]
        match = INSTRUCTION.match(line)
        if not match or not match[1]:
            continue
        parts = match[1].split("#", 1)[0].lower().split()
        while parts and parts[0] in PREFIXES:
            parts.pop(0)
        if (not parts or parts[0] not in I386 or
                (parts[0] == "nop" and len(parts) > 1) or
                LATER_REGISTER.search(" ".join(parts[1:]).split("<", 1)[0])):
            yield f"{member}: {line.strip()}"
        elif check_stack and parts[0] == "sub":
            stack = STACK_SUB.fullmatch(" ".join(parts[1:]))
            if stack:
                size = stack[1] or stack[2]
                if int(size, 16 if size.startswith("0x") else 10) >= 0x1000:
                    yield f"{member}: {line.strip()} (unprobed stack allocation)"


def candidates(folder):
    # This build uses .o and .a for GNU COFF, .obj and .lib for the
    # Watcom and Microsoft tools. The .o signature excludes host ELF tests.
    for path in sorted(folder.rglob("*")):
        if not path.is_file():
            continue
        suffix = path.suffix.lower()
        if suffix not in {".o", ".a", ".exe", ".dll", ".sys"}:
            continue
        with path.open("rb") as file:
            header = file.read(64)
            if suffix == ".o" and header.startswith(b"\x4c\x01"):
                yield path
            elif suffix == ".a" and header.startswith((b"!<arch>\n", b"!<thin>\n")):
                yield path
            elif header.startswith(b"MZ") and len(header) == 64:
                file.seek(struct.unpack_from("<I", header, 60)[0])
                pe = file.read(28)
                # GNU PE ld uses linker major version 2, as does Watcom.
                # Watcom's DOS stub identifies it separately.
                file.seek(64)
                if (pe.startswith(b"PE\0\0\x4c\x01") and
                        (path.name.lower() in WPA_IMAGES or
                         (pe[26:27] == b"\x02" and
                          b"This is a Windows" not in file.read(64)))):
                    yield path


def find_objdump():
    native = shutil.which(OBJDUMP)
    if native:
        return [native]
    wsl = shutil.which("wsl.exe")
    if wsl:
        probe = [wsl, "--exec", OBJDUMP]
        try:
            if subprocess.run(probe + ["--version"], capture_output=True).returncode == 0:
                return probe
        except OSError:
            pass
    return None


def check(path, objdump=None):
    path = Path(path).resolve()
    if not path.exists():
        print(f"i386 check: {path} does not exist")
        return 1
    command = [shutil.which(objdump) or objdump] if objdump else find_objdump()
    if objdump and Path(objdump).parent != Path("."):
        command = [str(Path(command[0]).resolve())]
    if not command:
        print(f"i386 check FAILED: {OBJDUMP} unavailable on PATH or in WSL; the gate cannot run")
        return 1
    files = list(candidates(path)) if path.is_dir() else [path]
    failed = False
    for artifact in files:
        try:
            # Relative paths also let WSL use the inherited Windows directory.
            disassembly = subprocess.run(
                command + ["-d", "-w", "-M", "intel", "--no-show-raw-insn",
                           "./" + artifact.name],
                cwd=artifact.parent, capture_output=True, text=True, errors="replace",
                check=True,
            )
        except (OSError, subprocess.CalledProcessError) as error:
            detail = getattr(error, "stderr", None) or str(error)
            print(f"i386 check: could not disassemble {artifact}: {detail.strip()}")
            failed = True
            continue
        bad = list(violations(disassembly.stdout, artifact.name.lower() in WPA_IMAGES))
        if bad:
            print(f"i386 check: {artifact}: {len(bad)} unsupported instructions")
            for line in bad[:20]:
                print("  " + line)
            failed = True
    if not failed:
        print(f"i386 check: {len(files)} artifacts passed")
    return int(failed)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("path", help="build folder or a single artifact")
    parser.add_argument("--objdump", help="explicit disassembler instead of PATH or WSL")
    args = parser.parse_args()
    return check(args.path, args.objdump)


if __name__ == "__main__":
    raise SystemExit(main())
