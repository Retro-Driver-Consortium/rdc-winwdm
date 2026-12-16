"""Host tests for the 386 instruction check.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import contextlib
import io
from pathlib import Path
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
    assert not list(violations(listing(["pause"]))), "PAUSE is NOP before the Pentium 4"
    extensions = [
        "cmovne eax,ebx", "sysenter", "sysexit", "rdtsc", "rdtscp", "cpuid", "ud2",
        "fxsave [eax]", "fxrstor [eax]", "sfence", "lfence", "mfence",
        "prefetcht0 [eax]", "movd eax,mm0", "emms", "paddd mm0,mm1",
        "movsd xmm0,xmm1", "vzeroupper", "bswap eax", "xadd [eax],ebx",
        "lock cmpxchg [eax],ebx", "data16 cs nop WORD PTR [eax]",
    ]
    assert len(list(violations(listing(extensions)))) == len(extensions)




def test_build_flags():
    compiler = shutil.which("i686-w64-mingw32-gcc")
    objdump = shutil.which(OBJDUMP)
    if not (compiler and objdump):
        print("check_i386 test: compiled COFF sample skipped (MinGW compiler or objdump unavailable)")
        return
    flags = ["-std=gnu99", "-O2", "-ffreestanding", "-fno-builtin", "-march=i386"]
    source = "int minimum(int a, int b) { return a < b ? a : b; }\n"
    with tempfile.TemporaryDirectory() as directory:
        sample = Path(directory) / "baseline.o"
        subprocess.run([compiler, *flags, "-x", "c", "-c", "-o", sample, "-"],
                       check=True, input=source, text=True)
        with contextlib.redirect_stdout(io.StringIO()):
            assert check(sample, objdump) == 0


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


def test_jump_tables():
    import check_i386
    tables = [(0x10100, 0x10110)]
    inside = "./WDF01000.SYS: 10104:\tsalc"
    after = "./WDF01000.SYS: 10110:\tbswap eax"
    before = "./WDF01000.SYS: 100fc:\tcmovne eax,ebx"
    assert check_i386.in_tables(inside, tables)
    assert not check_i386.in_tables(after, tables)
    assert not check_i386.in_tables(before, tables)
    assert check_i386.jump_tables(b"not a PE image") == []


def test_index_tables():
    import check_i386
    code, tables = [(0x11000, 0x12000)], [(0x1183c, 0x11850)]
    lines = ["   117f3:\tmovzx  eax,BYTE PTR [ebp+0x8]",
             "   117f7:\tcmp    eax,0x1b",
             "   117fa:\tja     0x11832",
             "   117fc:\tmovzx  eax,BYTE PTR [eax+0x11850]",
             "   11803:\tjmp    DWORD PTR [eax*4+0x1183c]"]
    assert check_i386.index_tables("\n".join(lines), tables, code) == ([(0x11850, 0x1186c)], [])
    # no bound, a jump through another register, a load into data, an entry inside
    unbounded = "\n".join(lines[:1] + lines[3:])
    assert check_i386.index_tables(unbounded, tables, code)[1]
    other = "\n".join(lines[:4] + ["   11803:\tjmp    DWORD PTR [ecx*4+0x1183c]"])
    assert check_i386.index_tables(other, tables, code)[1]
    data_load = "\n".join(lines[:3] + ["   117fc:\tmovzx  eax,BYTE PTR [eax+0x61444]", "   11803:\tret"])
    assert check_i386.index_tables(data_load, tables, code) == ([], [])
    assert check_i386.index_tables("\n".join(lines), tables, code, [0x11860])[1]
    # the span is half-open: an entry at its first byte is inside, one at its end is not
    assert check_i386.index_tables("\n".join(lines), tables, code, [0x11850])[1]
    assert check_i386.index_tables("\n".join(lines), tables, code, [0x1186c]) == ([(0x11850, 0x1186c)], [])
    jae = "\n".join(lines[:2] + ["   117fa:\tjae    0x11832"] + lines[3:])
    assert check_i386.index_tables(jae, tables, code) == ([(0x11850, 0x1186b)], [])
    # with the image's bytes: index values must name a slot of the jump table
    import struct
    data = bytearray(0x400 + 0x1000)
    data[0:2], data[60:64] = b"MZ", struct.pack("<I", 0x40)
    data[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", data, 0x44, 0x14C, 1)
    struct.pack_into("<H", data, 0x54, 0xE0)
    struct.pack_into("<HI", data, 0x58, 0x10B, 0)
    struct.pack_into("<I", data, 0x58 + 28, 0x10000)
    struct.pack_into("<IIII", data, 0x58 + 0xE0 + 8, 0x1000, 0x1000, 0x1000, 0x400)
    struct.pack_into("<I", data, 0x58 + 0xE0 + 36, 0x60000020)
    at = 0x400 + 0x850
    data[at:at + 0x1c] = bytes([k % 5 for k in range(0x1c)])
    assert check_i386.index_tables("\n".join(lines), tables, code, (), bytes(data)) == ([(0x11850, 0x1186c)], [])
    data[at + 0x1b] = 5
    assert check_i386.index_tables("\n".join(lines), tables, code, (), bytes(data))[1]


def test_unread_gaps():
    """Bytes after a table that are neither a table read nor padding fail."""
    import check_i386
    import struct
    data = bytearray(0x400 + 0x200)
    data[0:2], data[60:64] = b"MZ", struct.pack("<I", 0x40)
    data[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", data, 0x44, 0x14C, 1)
    struct.pack_into("<H", data, 0x54, 0xE0)
    struct.pack_into("<HI", data, 0x58, 0x10B, 0)
    struct.pack_into("<I", data, 0x58 + 28, 0x10000)
    struct.pack_into("<IIII", data, 0x58 + 0xE0 + 8, 0x200, 0x1000, 0x200, 0x400)
    struct.pack_into("<I", data, 0x58 + 0xE0 + 36, 0x60000020)
    span = [(0x11000, 0x11020)]
    masked = [(0x11000, 0x11008), (0x11008, 0x1100d)]
    data[0x40d:0x420] = b"\x8d\x49\x00" + b"\xcc" * 16
    assert check_i386.unread_gaps(bytes(data), span, masked) == []
    data[0x410:0x412] = b"\x0f\xc8"
    assert check_i386.unread_gaps(bytes(data), span, masked) == [0x11010]
    assert check_i386.unread_gaps(bytes(data), [(0x20000, 0x20010)], masked) == [0x20000]


def test_kmdf_image():
    """The linked framework image passes, and an altered copy carrying a 486
    instruction (BSWAP) in its first function is caught (record 0101,
    section 12)."""
    import check_i386
    image = SRC / "build/kmdf/x86/WDF01000.SYS"
    if not image.exists() or not check_i386.find_objdump():
        print("check_i386 test: WDF01000.SYS samples skipped (no image or no disassembler)")
        return
    data = bytearray(image.read_bytes())
    tables = check_i386.jump_tables(bytes(data))
    assert tables, "the framework image has switch jump tables"
    pe = int.from_bytes(data[60:64], "little")
    optsize = int.from_bytes(data[pe + 20:pe + 22], "little")
    first = pe + 24 + optsize
    raw = int.from_bytes(data[first + 20:first + 24], "little")
    image_map = image.with_suffix(".map")
    entries = check_i386.map_entries(image_map) if image_map.exists() else []
    _, filled = check_i386.masked_image(bytes(data), entries)
    # A function entry that directly follows a jump table (or its index
    # table): the decoding must restart there, so BSWAP placed on it is seen.
    after = sorted(end for _, end in filled if end in set(entries))
    assert after, "a function entry follows a jump table in the image"
    base = int.from_bytes(data[pe + 52:pe + 56], "little")
    text_va = base + int.from_bytes(data[first + 12:first + 16], "little")
    # The index tables the code references, read from the first pass: a
    # 486 instruction placed after one, before the next function entry, is
    # caught: by the decoding or as bytes that are not padding (the narrowed
    # mask of record 0101, section 4).
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        masked, _ = check_i386.masked_image(bytes(data), entries)
        (Path(folder) / "PASS1.SYS").write_bytes(masked)
        first_pass = subprocess.run(
            check_i386.find_objdump() + ["-d", "-w", "-M", "intel", "--no-show-raw-insn", "./PASS1.SYS"],
            cwd=folder, capture_output=True, text=True, errors="replace", check=True).stdout
    index, problems = check_i386.index_tables(first_pass, tables, check_i386.code_ranges(bytes(data)), entries)
    assert index and not problems, problems
    gaps = [end for _, end in index if not any(end <= e < end + 2 for e in entries)
            and any(end + 2 <= e for e in entries)]
    assert gaps, "an index table is followed by padding before the next entry"
    narrowed, _ = check_i386.masked_image(bytes(data), entries, index)
    assert narrowed[raw + gaps[0] - text_va] != 0x90 or data[raw + gaps[0] - text_va] == 0x90
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        good = Path(folder) / "WDF01000.SYS"
        good.write_bytes(bytes(data))
        for name, offset in (("ALTERED1.SYS", raw), ("ALTERED2.SYS", raw + after[0] - text_va),
                             ("ALTERED3.SYS", raw + gaps[0] - text_va)):
            altered = bytearray(data)
            altered[offset:offset + 2] = b"\x0f\xc8"
            (Path(folder) / name).write_bytes(bytes(altered))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            assert check(good, map_path=image_map) == 0
            assert check(Path(folder) / "ALTERED1.SYS", map_path=image_map) == 1
            assert check(Path(folder) / "ALTERED2.SYS", map_path=image_map) == 1
            assert check(Path(folder) / "ALTERED3.SYS", map_path=image_map) == 1
        assert out.getvalue().count("bswap") >= 2
        assert "neither a table read nor padding" in out.getvalue()


if __name__ == "__main__":
    test_jump_tables()
    test_index_tables()
    test_unread_gaps()
    test_kmdf_image()
    test_disassembly()
    test_build_flags()
    test_objdump()
    test_missing_objdump_fails()
    print("check_i386 test: baseline, unsupported instructions and build flags passed")
