"""Host tests for the WPA build's 386 instruction check.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import contextlib
import io
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
from check_i386 import OBJDUMP, candidates, check, violations


def listing(instructions):
    return "\n".join(f"   {offset:x}:\t{asm}" for offset, asm in enumerate(instructions))


def test_disassembly():
    baseline = listing(["push ebp", "mov eax, DWORD PTR [ebp+8]", "bsf ecx,eax",
                        "shld eax,edx,cl", "sete al", "rep movs DWORD PTR es:[edi],DWORD PTR ds:[esi]",
                        "movsd DWORD PTR es:[edi],DWORD PTR ds:[esi]", "fsin", "ret"])
    assert not list(violations(baseline))
    extensions = [
        "cmovne eax,ebx", "sysenter", "sysexit", "rdtsc", "rdtscp", "cpuid", "ud2",
        "fxsave [eax]", "fxrstor [eax]", "sfence", "lfence", "mfence",
        "prefetcht0 [eax]", "movd eax,mm0", "emms", "paddd mm0,mm1",
        "movsd xmm0,xmm1", "vzeroupper", "bswap eax", "xadd [eax],ebx",
        "lock cmpxchg [eax],ebx", "data16 cs nop WORD PTR [eax]", "pause",
    ]
    assert len(list(violations(listing(extensions)))) == len(extensions)


def test_stack_frames():
    for large, small, probed in [
        ("sub esp,0x1000", "sub esp,0xfff", "sub esp,eax"),
        ("sub $0x163c,%esp", "sub $32, %esp", "sub %eax,%esp"),
    ]:
        output = listing([large, small, probed])
        assert not list(violations(output))
        bad = list(violations(output, check_stack=True))
        assert len(bad) == 1 and large in bad[0] and "unprobed stack" in bad[0]


def test_build_flags():
    makefile = (SRC / "mk/wpaport.mk").read_text(encoding="ascii")
    flags = re.search(r"^WPA_CFLAGS\s*=\s*(.*)", makefile.replace("\\\n", " "), re.M)[1]
    assert re.findall(r"-march=\S+", flags) == ["-march=i386"]


def test_objdump():
    assembler = shutil.which("i686-w64-mingw32-as")
    objdump = shutil.which(OBJDUMP)
    archiver = shutil.which("i686-w64-mingw32-ar")
    if not (assembler and objdump and archiver):
        print("check_i386 test: live COFF samples skipped (MinGW binutils unavailable)")
        return

    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        positive, negative = folder / "baseline.o", folder / "extension.o"
        for path, source in [(positive, "movl %eax, %ebx\nret\n"),
                             (negative, "cmovnel %eax, %ebx\nret\n")]:
            subprocess.run([assembler, "-o", path, "-"], check=True, input=source, text=True)
        archive = folder / "extension.a"
        subprocess.run([archiver, "rcs", archive, negative], check=True)
        (folder / "host.o").write_bytes(b"\x7fELF")
        assert set(candidates(folder)) == {positive, negative, archive}

        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            assert check(positive, objdump) == 0
            assert check(folder, objdump) == 1
            assert check(archive, objdump) == 1
        result = output.getvalue()
        assert "1 artifacts passed" in result
        assert "extension.a: 1 unsupported instructions" in result
        assert "extension.o: 1 unsupported instructions" in result
        assert "cmovne" in result


def test_missing_objdump_fails():
    import check_i386
    with tempfile.TemporaryDirectory() as folder:
        sample = Path(folder) / "sample.o"
        sample.write_bytes(b"x")
        saved = check_i386.find_objdump
        check_i386.find_objdump = lambda: None
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                result = check(sample)
        finally:
            check_i386.find_objdump = saved
        assert result == 1, "a missing disassembler must fail the gate"
        assert "FAILED" in out.getvalue()


if __name__ == "__main__":
    test_disassembly()
    test_stack_frames()
    test_build_flags()
    test_objdump()
    test_missing_objdump_fails()
    print("check_i386 test: baseline, unsupported instructions, stack frames and build flags passed")
