"""Check compiler and linked code for instructions outside the 386/387 baseline.

An image linked by Microsoft's linker (WDF01000.SYS, design record 0101) holds
switch jump tables inside its code section, which a linear disassembly decodes
as instructions. For a PE32 image the jump tables are found from its base
relocations: two or more relocated dwords at consecutive four-byte offsets of
an executable section, each holding an address in an executable section. A
table's bytes are filled with NOP in a copy before that copy is decoded, so
the decoding restarts exactly at the table's end. With the image's linker
map (--map) the image is decoded twice: first with the bytes from each table
to the next function entry the map names filled too, from which the switch
index tables the code references are read (index_tables()); then with only
the jump tables and those index tables filled, so that any other byte
between a table and the next entry (padding, or an instruction placed there)
is decoded and checked. An index load whose bound or table jump cannot be
read fails the check.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile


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
# PAUSE (F3 90) is NOP with a REP prefix to every processor before the
# Pentium 4, which ignores the prefix, so it runs on a 386.
I386.add("pause")
LATER_REGISTER = re.compile(r"\b(?:[xyz]mm\d+|mm[0-7]|cr[4-9])\b")


STACK_SUB = re.compile(
    r"(?:esp,\s*(0x[0-9a-f]+|[0-9]+)|\$(0x[0-9a-f]+|[0-9]+),\s*%esp)"
)


def jump_tables(data):
    """The jump tables of a PE32 image, as (start, end) virtual addresses with
    the image base, from its base relocations; [] when it is not a PE32 image
    or has no relocations."""
    if data[:2] != b"MZ" or len(data) < 64:
        return []
    pe = struct.unpack_from("<I", data, 60)[0]
    if data[pe:pe + 4] != b"PE\0\0" or struct.unpack_from("<H", data, pe + 24)[0] != 0x10B:
        return []
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    if struct.unpack_from("<I", data, pe + 24 + 92)[0] <= 5:
        return []
    reloc_rva, reloc_size = struct.unpack_from("<II", data, pe + 24 + 96 + 5 * 8)
    sections = []
    for i in range(nsec):
        o = pe + 24 + optsize + i * 40
        vsize, va, rsize, raw = struct.unpack_from("<IIII", data, o + 8)
        flags = struct.unpack_from("<I", data, o + 36)[0]
        sections.append((va, max(vsize, rsize), raw, rsize, bool(flags & 0x20000000)))

    def section(rva):
        for s in sections:
            if s[0] <= rva < s[0] + s[1]:
                return s
        return None

    def dword(rva):
        s = section(rva)
        if not s or rva - s[0] + 4 > s[3]:
            return None
        return struct.unpack_from("<I", data, s[2] + rva - s[0])[0]

    s = section(reloc_rva)
    if not reloc_size or not s:
        return []
    o = s[2] + reloc_rva - s[0]
    end, relocs = o + reloc_size, []
    while o + 8 <= end:
        page, size = struct.unpack_from("<II", data, o)
        if size < 8:
            break
        for k in range((size - 8) // 2):
            entry = struct.unpack_from("<H", data, o + 8 + 2 * k)[0]
            if entry >> 12 == 3:
                relocs.append(page + (entry & 0xFFF))
        o += size

    def is_entry(rva):
        if rva & 3:
            return False  # a jump table's entries are four-byte aligned
        where, value = section(rva), dword(rva)
        target = section(value - base) if value is not None and value >= base else None
        return bool(where and where[4] and target and target[4])

    tables, run = [], []
    for rva in sorted(relocs) + [None]:
        entry = rva is not None and is_entry(rva)
        if entry and run and rva == run[-1] + 4:
            run.append(rva)
            continue
        if len(run) >= 2:
            tables.append((base + run[0], base + run[-1] + 4))
        run = [rva] if entry else []
    return tables


ADDRESS = re.compile(r"\s*([0-9a-f]+):")


def in_tables(line, tables):
    """Whether a finding (as violations() gives it) starts inside a table."""
    match = ADDRESS.match(line.split(": ", 1)[-1])
    if not match:
        return False
    address = int(match[1], 16)
    return any(start <= address < end for start, end in tables)


MAP_ENTRY = re.compile(r"^\s*[0-9a-f]{4}:[0-9a-f]{8}\s+\S+\s+([0-9a-f]{8})\s+f\s", re.I)


def map_entries(map_path):
    """The function entries (virtual addresses with the image base) that a
    Microsoft linker map names, from its lines flagged f."""
    entries = set()
    with open(map_path, encoding="ascii", errors="replace") as f:
        for line in f:
            match = MAP_ENTRY.match(line)
            if match:
                entries.add(int(match[1], 16))
    return sorted(entries)


def code_ranges(data):
    """The executable sections of a PE32 image as (start, end) virtual
    addresses with the image base; [] when it is not a PE32 image."""
    if data[:2] != b"MZ" or len(data) < 64:
        return []
    pe = struct.unpack_from("<I", data, 60)[0]
    if data[pe:pe + 4] != b"PE\0\0" or struct.unpack_from("<H", data, pe + 24)[0] != 0x10B:
        return []
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    ranges = []
    for i in range(nsec):
        o = pe + 24 + optsize + i * 40
        vsize, va, rsize = struct.unpack_from("<III", data, o + 8)
        if struct.unpack_from("<I", data, o + 36)[0] & 0x20000000:
            ranges.append((base + va, base + va + max(vsize, rsize)))
    return ranges


LINE = re.compile(r"^\s*([0-9a-f]+):\s+(\S+)\s*(.*?)\s*$")
INDEX_LOAD = re.compile(r"(e[a-ds][xip]),BYTE PTR \[(e[a-ds][xip])\+0x([0-9a-f]+)\]")
TABLE_JUMP = re.compile(r"DWORD PTR \[(e[a-ds][xip])\*4\+0x([0-9a-f]+)\]")
BOUND = re.compile(r"(e[a-ds][xip]),0x([0-9a-f]+)")


def index_tables(output, tables, ranges, entries=(), data=None):
    """The switch index tables the code references, as (start, end) virtual
    addresses, read from a disassembly: an index load `movzx r2,BYTE PTR
    [r1+T]` with T in an executable section, directly followed by `jmp DWORD
    PTR [r2*4+J]` with J a jump table's start, and preceded within three
    instructions by `cmp r1,N` and then `ja` (the index takes 0 to N, the
    table is N + 1 bytes) or `jae` (0 to N - 1, N bytes). Returns the tables and the problems found:
    an index load into code whose bound or jump cannot be read, or a table
    that crosses a function entry."""
    starts = {start: end for start, end in tables}
    found, problems, recent, pending = [], [], [], None
    for line in output.splitlines():
        match = LINE.match(line)
        if not match:
            continue
        address, mnemonic, operands = int(match[1], 16), match[2], match[3]
        if pending:
            load_at, dest, index, table, bound = pending
            pending = None
            jump = TABLE_JUMP.fullmatch(operands) if mnemonic == "jmp" else None
            if not jump or jump[1] != dest or int(jump[2], 16) not in starts:
                problems.append(f"{load_at:x}: index load not followed by its table jump")
            elif bound is None:
                problems.append(f"{load_at:x}: index load without a cmp and ja/jae bound")
            else:
                found.append((table, table + bound + 1, int(jump[2], 16)))
        load = INDEX_LOAD.fullmatch(operands) if mnemonic == "movzx" else None
        if load and any(lo <= int(load[3], 16) < hi for lo, hi in ranges):
            bound = None
            for k in range(len(recent) - 1):
                cmp_mn, cmp_ops = recent[k]
                if cmp_mn == "cmp" and recent[k + 1][0] in ("ja", "jae", "jnb"):
                    b = BOUND.fullmatch(cmp_ops)
                    if b and b[1] == load[2]:
                        bound = int(b[2], 16) - (recent[k + 1][0] != "ja")
            pending = (address, load[1], load[2], int(load[3], 16), bound)
        recent = (recent + [(mnemonic, operands)])[-3:]
    if pending:
        problems.append(f"{pending[0]:x}: index load not followed by its table jump")
    result = []
    for start, end, jump in found:
        # half-open span [start, end): an entry at its start is inside too
        if any(start <= e < end for e in entries):
            problems.append(f"{start:x}: index table crosses a function entry")
            continue
        if data is not None:
            # Every index names a slot of its jump table: a bound read too
            # long (code taken for the table) shows as a value past the end.
            slots = (starts[jump] - jump) // 4
            values = read_va(data, start, end - start)
            if values is None:
                problems.append(f"{start:x}: index table not in the image's file data")
                continue
            if any(v >= slots for v in values):
                problems.append(f"{start:x}: index table values outside its jump table's {slots} slots")
                continue
        if (start, end) not in result:
            result.append((start, end))
    return result, problems


def read_va(data, va, size):
    """size bytes of a PE32 image at a virtual address with the image base,
    or None when they are not all in one section's file data."""
    pe = struct.unpack_from("<I", data, 60)[0]
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    for i in range(nsec):
        o = pe + 24 + optsize + i * 40
        _, sva, rsize, raw = struct.unpack_from("<IIII", data, o + 8)
        if base + sva <= va and va + size <= base + sva + rsize:
            got = data[raw + va - base - sva:raw + va - base - sva + size]
            return got if len(got) == size else None
    return None


PADDING = (b"\x8d\xa4\x24\x00\x00\x00\x00", b"\x8d\x64\x24\x00", b"\x8d\x49\x00", b"\x8b\xff",
           b"\xcc", b"\x90")


def unread_gaps(data, spans, masked):
    """Within the first pass's spans (each table to the next function entry),
    the bytes the second pass leaves unmasked must be the compiler's
    alignment padding (INT3, NOP, and the LEA and MOV forms of no effect it
    pads with), so that no table the index reading missed (a word index
    table, a form it does not read) is decoded as code. Returns the virtual
    addresses where other bytes start."""
    pe = struct.unpack_from("<I", data, 60)[0]
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    covered = sorted(masked)
    bad = []
    for start, end in spans:
        raw = None
        for i in range(nsec):
            o = pe + 24 + optsize + i * 40
            vsize, va, rsize, offset = struct.unpack_from("<IIII", data, o + 8)
            if base + va <= start < base + va + rsize:
                raw, top = offset - (base + va), min(end, base + va + rsize)
        if raw is None:
            bad.append(start)
            continue
        at = start
        while at < top:
            hit = [b for a, b in covered if a <= at < b]
            if hit:
                at = max(hit)
                continue
            pad = next((p for p in PADDING if data[raw + at:raw + at + len(p)] == p
                        and at + len(p) <= top), None)
            if pad is None:
                bad.append(at)
                break
            at += len(pad)
    return bad


def masked_image(data, entries=(), index=None):
    """A copy of a PE32 image with its jump tables filled with NOP, and the
    ranges filled; the image itself and [] when it has no tables. Given
    index (the index tables, as index_tables() gives them), those are filled
    too and nothing else; otherwise, given the function entries, the bytes
    from each table to the next entry in its section are filled (the first
    pass, which reads the index tables' references)."""
    tables = jump_tables(data)
    if not tables:
        return data, []
    if index is not None:
        out, filled = bytearray(data), []
        pe = struct.unpack_from("<I", data, 60)[0]
        nsec = struct.unpack_from("<H", data, pe + 6)[0]
        optsize = struct.unpack_from("<H", data, pe + 20)[0]
        base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
        for start, end in list(tables) + list(index):
            for i in range(nsec):
                o = pe + 24 + optsize + i * 40
                vsize, va, rsize, raw = struct.unpack_from("<IIII", data, o + 8)
                va += base
                if va <= start < va + rsize:
                    lo, hi = raw + start - va, raw + min(end, va + rsize) - va
                    out[lo:hi] = b"\x90" * (hi - lo)
            filled.append((start, end))
        return bytes(out), filled
    pe = struct.unpack_from("<I", data, 60)[0]
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    sections = []
    for i in range(nsec):
        o = pe + 24 + optsize + i * 40
        vsize, va, rsize, raw = struct.unpack_from("<IIII", data, o + 8)
        sections.append((base + va, rsize, raw))
    out, filled = bytearray(data), []
    for start, end in tables:
        for va, size, raw in sections:
            if not va <= start < va + size:
                continue
            following = [e for e in entries if end <= e <= va + size]
            if following:
                end = following[0]
            lo, hi = raw + start - va, raw + min(end, va + size) - va
            out[lo:hi] = b"\x90" * (hi - lo)
        filled.append((start, end))
    return bytes(out), filled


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


def check(path, objdump=None, map_path=None):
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

    def disassemble(artifact, masked=None):
        target, scratch = artifact, None
        if masked is not None:
            # WSL's disassembler may hold the folder briefly after it exits.
            scratch = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
            target = Path(scratch.name) / artifact.name
            target.write_bytes(masked)
        try:
            # Relative paths also let WSL use the inherited Windows directory.
            return subprocess.run(
                command + ["-d", "-w", "-M", "intel", "--no-show-raw-insn",
                           "./" + target.name],
                cwd=target.parent, capture_output=True, text=True, errors="replace",
                check=True,
            ).stdout
        finally:
            if scratch:
                scratch.cleanup()

    for artifact in files:
        try:
            masked = None
            if artifact.suffix.lower() in {".sys", ".dll", ".exe"}:
                data = artifact.read_bytes()
                entries = map_entries(map_path) if map_path else ()
                masked, filled = masked_image(data, entries)
                if not filled:
                    masked = None
                elif entries:
                    # First pass: tables masked to the next entry, so that the
                    # index loads are read; second pass: only the jump tables
                    # and the index tables those loads name are masked.
                    index, problems = index_tables(disassemble(artifact, masked),
                                                   jump_tables(data), code_ranges(data), entries, data)
                    if problems:
                        print(f"i386 check: {artifact}: {len(problems)} index tables not read")
                        for line in problems[:20]:
                            print("  " + line)
                        failed = True
                        continue
                    masked, narrowed = masked_image(data, entries, index)
                    gaps = unread_gaps(data, filled, narrowed)
                    if gaps:
                        print(f"i386 check: {artifact}: {len(gaps)} spans after a table hold bytes "
                              "that are neither a table read nor padding")
                        for at in gaps[:20]:
                            print(f"  {at:x}")
                        failed = True
                        continue
            output = disassemble(artifact, masked)
        except (OSError, subprocess.CalledProcessError) as error:
            detail = getattr(error, "stderr", None) or str(error)
            print(f"i386 check: could not disassemble {artifact}: {detail.strip()}")
            failed = True
            continue
        bad = list(violations(output, artifact.name.lower() in WPA_IMAGES))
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
    parser.add_argument("--map", help="the image's linker map, for its function entries")
    args = parser.parse_args()
    return check(args.path, args.objdump, args.map)


if __name__ == "__main__":
    raise SystemExit(main())
