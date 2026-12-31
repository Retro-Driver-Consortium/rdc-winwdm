"""The driver host's event and semaphore object types (host/hobjtypepure.h),
over qa/hobjtype_test.c, with altered copies; what of host/hobjtype.c and
host/hwdm.c it rests on; and, with --kernels DIR (nt31, nt35, nt351 and nt40,
as host_resolve.py --exports takes them, and nt31rtm, the diskettes' build of
NT 3.1, 528), the table's rows against the kernel
files (design record 0185, section 2.4).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
PURE = SRC / "host/hobjtypepure.h"
CASES = (
    ("identity not asked for", "    if (!row) {\n        ops->Say(\"object types: kernel not identified\");\n        return;\n    }\n",
     "    if (!row) row = whTypeRows;\n", "unidentified"),
    ("the routine's cell not compared", "&value) && value == ops->Base + row->Routine;", "&value);", "another routine"),
    ("the close cell not compared", "4 * closeAt, &value) || value != closeNt) return 0;", "4 * closeAt, &value)) return 0;",
     "another close"),
    ("the type given out before it is verified",
     "    if (type && (WhTypeTry(ops, handle, type) < 0 || !ops->FileType ||\n"
     "                 WhTypeTry(ops, handle, ops->FileType) != WH_TYPE_MISMATCH)) type = 0;\n", "", "another word where the type should be"),
    ("a check's reference kept", "    if (status >= 0) ops->Release(body);\n    return status;\n", "    (void)body;\n    return status;\n", "both"),
    ("the event withheld with the semaphore", "    if (*event && *semaphore &&\n",
     "    if (!*semaphore) *event = 0;\n    if (*event && *semaphore &&\n", "close cell unreadable"),
    ("the table looked through, not read at its place",
     "    if (!ops->Cell(row->Table + 4 * closeAt, &value) || value != closeNt) return 0;",
     "    { unsigned long at; for (at = 0x1000; at < 0x2000; at += 4) (void)ops->Cell(at, &value); }\n"
     "    if (!ops->Cell(row->Table + 4 * closeAt, &value) || value != closeNt) return 0;", "row->Table + 4 * row->Semaphore"),
    ("the stub kept", "    ops->StubFree();\n", "", "both"),
    ("a key's type that an event has too", "return status == WH_TYPE_MISMATCH ? type : 0;", "return type;", "a kernel that does not check"),
    ("a key's type not tried on the key", "    if (!type || ops->Reference(key, type, &body) < 0) return 0;\n    ops->Release(body);\n",
     "    if (!type) return 0;\n", "another word where the type should be"),
    ("a key's type from an unknown kernel", "    if (!row || ops->Reference(key, 0, &body) < 0) return 0;",
     "    if (!row) row = whTypeRows;\n    if (ops->Reference(key, 0, &body) < 0) return 0;", "unidentified"),
    ("NT 3.1 build 528 with build 511's routine", "0x70990UL, WH_TYPE_BEHIND_8", "0x70980UL, WH_TYPE_BEHIND_8", "the row"),
)


def model():
    original = PURE.read_text(encoding="ascii")
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="hobjtype-") as temporary:
        temporary = Path(temporary)
        binary = temporary / "hobjtype_test"

        def run(text):
            (temporary / "hobjtypepure.h").write_text(text, encoding="ascii")
            subprocess.run([*cc, "-m32", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-fno-strict-aliasing",
                            "-I", str(temporary), str(SRC / "qa/hobjtype_test.c"), "-o", str(binary)], check=True, timeout=60)
            return subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)

        result = run(original)
        print(result.stdout, end="")
        assert result.returncode == 0, result
        for name, before, after, diagnostic in CASES:
            assert original.count(before) == 1, name
            result = run(original.replace(before, after))
            assert result.returncode == 1 and diagnostic in result.stdout, (name, result)
    print("hobjtype_test: %d altered copies caught" % len(CASES))


def sources():
    hwdm = (SRC / "host/hwdm.c").read_text(encoding="ascii")
    table = hwdm[hwdm.index("const WH_EXPORT WhKernelFallback5[] = {"):]
    table = table[:table.index("};")]
    assert 'E("ExEventObjectType", &WhEventType)' in table and 'E("ExSemaphoreObjectType", &WhSemaphoreType)' in table
    own = (SRC / "host/hobjtype.c").read_text(encoding="ascii")
    assert "    WhKeyType = WhKeyTypeFind(&ops, row, key);\n" in own and own.count("    keyTypeInit(row);\n") == 1
    assert "WhObjectTypesInit();" in hwdm[hwdm.index("NTSTATUS WhWdmInit(VOID)"):hwdm.index("VOID WhWdmExit(VOID)")]
    event = (SRC / "host/hkernel2.c").read_text(encoding="ascii")
    event = event[event.index("static NTSTATUS createNotificationEvent("):]
    assert "type ? *type : WhEventType, KernelMode," in event[:event.index("\n}\n")]


ROW = re.compile(r"\{ (0x[0-9A-F]+)UL, (0x[0-9A-F]+)UL, (0x[0-9A-F]+)UL, (0x[0-9A-F]+)UL, (0x[0-9A-F]+), (0x[0-9A-F]+), "
                 r"(0x[0-9A-F]+)UL, WH_TYPE_(\w+) \}")
# ObReferenceObjectByPointer's look at the type, from the body it is given.
# mov r, [body - 8 or - 0Ch]; cmp [r + 0Ch], r, or sub body, 18h; cmp [body + 8], r.
FORMS = {"BEHIND_8": rb"\x8b.\xf8.*?\x39.\x0c", "BEHIND_C": rb"\x8b.\xf4.*?\x39.\x0c", "AT_10": rb"\x83.\x18.*?\x39.\x08"}


def kernels(folder):
    rows = {int(m[1], 16): [int(x, 16) for x in m.groups()[1:7]] + [m[8]] for m in ROW.finditer(PURE.read_text(encoding="ascii"))}
    assert len(rows) == 5
    read = []
    for release in ("nt31", "nt31rtm", "nt35", "nt351", "nt40"):
        found = [f for f in (Path(folder) / release).iterdir() if f.name.lower() == "ntoskrnl.exe"] \
            if (Path(folder) / release).is_dir() else []
        if not found:
            continue
        image = found[0].read_bytes()
        u32 = lambda at: struct.unpack_from("<I", image, at)[0]
        u16 = lambda at: struct.unpack_from("<H", image, at)[0]
        pe = u32(0x3C)
        if u32(pe + 8) not in rows:
            print("hobjtype_test: %s: another build, not a row of the table" % release)
            continue
        checksum, size, tableAt, section, semaphore, routine, form = rows[u32(pe + 8)]
        assert (u32(pe + 0x58), u32(pe + 0x50)) == (checksum, size), release
        base = u32(pe + 0x34)
        sections = [struct.unpack_from("<8s4I", image, pe + 24 + u16(pe + 20) + 40 * i) for i in range(u16(pe + 6))]

        def place(rva):
            for name, virtual, at, raw, file in sections:
                if at <= rva < at + max(virtual, raw):
                    return file + rva - at, name.rstrip(b"\0")
            raise AssertionError(hex(rva))

        exports = place(u32(pe + 0x78))[0]
        functions, names, ordinals = (place(u32(exports + n))[0] for n in (0x1C, 0x20, 0x24))
        table = {}
        for i in range(u32(exports + 0x18)):
            at = place(u32(names + 4 * i))[0]
            table[image[at:image.index(b"\0", at)].decode("ascii")] = u32(functions + 4 * u16(ordinals + 2 * i))
        services, where = place(tableAt)
        assert where == b".data", (release, where)

        def index(name, arguments):
            stub = image[place(table[name])[0]:][:14]
            assert stub[0] == 0xB8 and stub[5:12] == bytes.fromhex("8d542404cd2ec2") and stub[12:] == bytes((arguments, 0)), name
            return struct.unpack_from("<I", stub, 1)[0]

        assert index("ZwCreateSection", 0x1C) == section and semaphore == section + 1
        assert index("ZwCreateSymbolicLinkObject", 0x10) == section + 2
        for name, arguments in (("Close", 4), ("WriteFile", 0x24)):
            assert u32(services + 4 * index("Zw" + name, arguments)) == base + table["Nt" + name], name
        assert u32(services + 4 * semaphore) == base + routine
        body = image[place(routine)[0]:][:0x200]
        assert b"\xc2\x14\x00" in body and struct.pack("<I", 0xC000000D) in body, release
        look = image[place(table["ObReferenceObjectByPointer"])[0]:][:0x40]
        assert re.search(FORMS[form], look, re.S), (release, form)
        read.append(release)
    print("hobjtype_test: rows verified against the kernel files of %s" % (", ".join(read) or "no release"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("selftest", nargs="?", choices=("selftest",))
    parser.add_argument("--kernels")
    arguments = parser.parse_args()
    sources()
    model()
    if arguments.kernels:
        kernels(arguments.kernels)
    else:
        print("hobjtype_test: the rows were not read against the kernel files (--kernels DIR)")
