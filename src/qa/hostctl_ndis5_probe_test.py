"""Compare HOSTCTL's NDIS 5 companion writer and its tables with wkn51probe.py.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later

Run with "selftest" for the synthetic fixtures; any further arguments are
vendor images compared too (they are never committed).
"""
from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))
from mkdetect import image, FILE_ALIGNMENT, SECTION_ALIGNMENT  # noqa: E402
from wkn51probe import MAX_CARRIED_SIZE, NDIS5_SHARED_PROVIDERS, companion  # noqa: E402


def wkn51_names():
    """The name sets wkn51probe.py's required_imports reads."""
    source = (SRC / "ndis" / "wkn51.c").read_text(encoding="ascii")
    overrides = re.findall(r'(?:/\*\s*(native|me|se)\s*\*/\s*)?\bE\("([^"]+)"', source)
    local = {name for provider, name in overrides if provider == ""}
    me = {name for provider, name in overrides if provider == "me"}
    se = {name for provider, name in overrides if provider == "se"}
    kernel = set(re.findall(r'\bK\("([^"]+)"', source))
    mdl = set(re.findall(r'\bM\("([^"]+)"', source))
    return local, me, se, kernel, mdl


def check_tables():
    source = (SRC / "qa" / "hostctl_ndis5_probe.h").read_text(encoding="ascii")
    local, me, se, kernel, mdl = wkn51_names()
    for label, names in (("Local", local), ("MeLocal", me), ("SeLocal", se), ("Kernel", kernel), ("Mdl", mdl)):
        table = re.search(r"hcN5" + label + r"\[\] = \{(.*?)\};", source, re.S)
        assert table, label
        entries = re.findall(r'"([^"]+)"', table[1])
        assert len(entries) == len(names) and set(entries) == names, label
    table = re.search(r"hcN5Shared\[\] = \{(.*?)\};", source, re.S)
    assert table and {("ntoskrnl.exe", n) for n in re.findall(r'"([^"]+)"', table[1])} == NDIS5_SHARED_PROVIDERS
    return local, me, se, kernel, mdl


def parity(tool, reference, driver, me):
    flag = ["--me"] if me else []
    target = reference.parent / ("hostctl-me.sys" if me else "hostctl.sys")
    expected = reference / (driver.name + ".W51.SYS")
    if expected.exists():
        expected.unlink()
    subprocess.run([sys.executable, "-B", INSTALLER / "wkn51probe.py"] + flag + [driver, reference],
                   check=True, capture_output=True)
    subprocess.run([tool, "--ndis5-probe"] + flag + [driver, target], check=True)
    assert target.read_bytes() == expected.read_bytes(), (driver.name, me)
    return target.read_bytes()


def refuse(tool, reference, driver, reason):
    target = reference.parent / "refused.sys"
    for command in ([sys.executable, "-B", INSTALLER / "wkn51probe.py", driver, reference],
                    [tool, "--ndis5-probe", driver, target]):
        result = subprocess.run(command, capture_output=True, text=True, check=False)
        assert result.returncode != 0 and reason in result.stderr, result
    assert not target.exists() and not (reference / (driver.name + ".W51.SYS")).exists()


def importer(rows):
    """A driver importing ROWS, in order and duplicates kept: companion's
    import table without its exports, so not held to its 65535 rows."""
    pe_rva = SECTION_ALIGNMENT
    code = bytearray(len(rows) * 20 + 20)
    for index, (module, name) in enumerate(rows):
        module_rva = pe_rva + len(code)
        code += module.encode("ascii") + b"\0"
        code += bytes(len(code) % 2)
        hint = pe_rva + len(code)
        code += b"\0\0" + name.encode("ascii") + b"\0"
        code += bytes((-len(code)) % 4)
        lookup = len(code)
        code += struct.pack("<4I", hint, 0, hint, 0)
        struct.pack_into("<5I", code, index * 20, pe_rva + lookup, 0, 0, module_rva, pe_rva + lookup + 8)
    header = bytearray(image("ndis.sys", "NdisMRegisterDevice")[:FILE_ALIGNMENT])
    opt = 0x40 + 24
    virtual = len(code)
    code.extend(bytes((-virtual) % FILE_ALIGNMENT))
    struct.pack_into("<I", header, opt + 8, len(code))
    struct.pack_into("<I", header, opt + 0x38, pe_rva + virtual + (-virtual) % SECTION_ALIGNMENT)
    struct.pack_into("<II", header, opt + 0x60, 0, 0)
    struct.pack_into("<II", header, opt + 0x68, pe_rva, (len(rows) + 1) * 20)
    struct.pack_into("<III", header, opt + 0xE0 + 8, virtual, pe_rva, len(code))
    return header + code


def exported(data):
    """The export names of a written companion."""
    pe_rva, raw = 0x1000, 0x200
    exports, _ = struct.unpack_from("<II", data, 0x58 + 96)
    at = raw + exports - pe_rva
    count, = struct.unpack_from("<I", data, at + 24)
    names, = struct.unpack_from("<I", data, at + 32)
    result = set()
    for i in range(count):
        rva, = struct.unpack_from("<I", data, raw + names - pe_rva + 4 * i)
        end = data.index(b"\0", raw + rva - pe_rva)
        result.add(data[raw + rva - pe_rva:end].decode("ascii"))
    return result


def main(tool, vendor):
    local, me, se, kernel, mdl = check_tables()
    one = lambda names: sorted(names)[0]
    signature = {("ndis.sys", "NdisAllocateBuffer"), ("ntoskrnl.exe", "IoFreeMdl")}
    rows = ({("NDIS.SYS", name) for name in sorted(local)[:6]} |
            {("ndis.sys", name) for name in me} | {("ndis.sys", name) for name in se} |
            {("ntoskrnl.exe", name) for name in kernel} | {("NTOSKRNL.EXE", one(kernel))} |
            {("ndis.sys", name) for name in mdl if name.startswith("Ndis") and name != "NdisFreeBuffer"} |
            {("ntoskrnl.exe", name) for name in mdl if not name.startswith("Ndis")} |
            {("ndis.sys", "NdisMSleep"), ("HAL.DLL", "#37"), ("ntoskrnl.exe", "KeInitializeEvent"),
             ("usbd.sys", "USBD_ParseConfigurationDescriptorEx"), ("a", "KeA"), ("a.dll", "KeB"),
             ("ntoskrnl.exe", "MmGetPhysicalAddress")})
    with TemporaryDirectory(dir=SRC / "build") as directory:
        work = Path(directory)
        reference = work / "reference"
        reference.mkdir()
        cases = {
            "ntform.sys": rows,
            "native.sys": rows | {("ndis.sys", "NdisFreeBuffer")},
            "partial.sys": {r for r in rows if r[1] != "IoFreeMdl"},
            "bare.sys": {("ndis.sys", "NdisMRegisterMiniport")},
            "empty.sys": set(),
        }
        outputs = {}
        for filename, imports in cases.items():
            fixture = work / filename
            fixture.write_bytes(companion(imports, fixture.name))
            for flag in (False, True):
                outputs[filename, flag] = exported(parity(tool, reference, fixture, flag))
        # The fixtures reach every branch: the translation names leave only
        # on the NT-form signature, the Me names stay only on Me.
        translated = {"ndis.sys!" + n for n in mdl - local - me
                      if n.startswith("Ndis") and n != "NdisFreeBuffer"}
        assert not translated & outputs["ntform.sys", False]
        assert translated <= outputs["native.sys", False] and translated <= outputs["partial.sys", False]
        assert not {"ndis.sys!" + n for n in me} & outputs["ntform.sys", False]
        # A Me name that is also an MDL translation name leaves on the NT-form signature.
        assert {"ndis.sys!" + n for n in me - mdl} <= outputs["ntform.sys", True]
        # The se names stay on 98 SE (native there) and leave on Me (served there).
        assert {"ndis.sys!" + n for n in se} <= outputs["ntform.sys", False]
        assert not {"ndis.sys!" + n for n in se} & outputs["ntform.sys", True]
        assert "ntoskrnl.exe!IoFreeMdl" in outputs["ntform.sys", False]
        assert not {"ntoskrnl.exe!" + n for n in kernel} & outputs["ntform.sys", False]
        assert {"ntoskrnl.exe!" + n for _, n in NDIS5_SHARED_PROVIDERS} <= outputs["empty.sys", False]
        fixture = work / "boundary.sys"
        fixture.write_bytes(companion(signature, fixture.name).ljust(MAX_CARRIED_SIZE, b"\xa5"))
        parity(tool, reference, fixture, False)

        # The 65533-row bound, counted after the translation names leave and
        # the shared rows join; module-case duplicates take the walk past its
        # early collapse at 65536 + slack (slack: the translation names).
        ordered = [("ndis.sys", "NdisAllocateBuffer"), ("ntoskrnl.exe", "IoFreeMdl")]
        ordered += [("ndis.sys", n) for n in sorted(mdl) if n.startswith("Ndis") and n != "NdisFreeBuffer"]
        fixture = work / "few.sys"
        fixture.write_bytes(importer(ordered))
        fixed = len(exported(parity(tool, reference, fixture, False))) - 2
        filler = [("x.sys", "F%05d" % i) for i in range(65533 - fixed)]
        rows = ordered + filler + [("X.SYS", n) for _, n in filler[:len(mdl) + 8]]
        assert len(rows) > 65536 + len(mdl)
        fixture = work / "bound.sys"
        fixture.write_bytes(importer(rows))
        assert len(exported(parity(tool, reference, fixture, False))) == 65533 + 2
        fixture = work / "over.sys"
        fixture.write_bytes(importer(rows + [("x.sys", "F65533")]))
        refuse(tool, reference, fixture, "too many native imports")
        fixture = work / "flood.sys"
        fixture.write_bytes(importer(ordered + [("x.sys", "F%05d" % i) for i in range(65536 + len(mdl))]))
        refuse(tool, reference, fixture, "too many native imports")

        fixture = work / "ordinal.sys"
        fixture.write_bytes(companion(signature | {("ndis.sys", "#12")}, fixture.name))
        refuse(tool, reference, fixture, "import NDIS functions by name")
        fixture = work / "invalid.sys"
        fixture.write_bytes(b"MZ".ljust(64, b"\0"))
        refuse(tool, reference, fixture, "PE")
        fixture = work / "large.sys"
        fixture.write_bytes(companion(signature, fixture.name).ljust(MAX_CARRIED_SIZE + 1, b"\0"))
        refuse(tool, reference, fixture, "exceeds 16 MiB")
        fixture = work / "delay.sys"
        delayed = bytearray(companion(signature, fixture.name))
        struct.pack_into("<II", delayed, 0x58 + 96 + 13 * 8, 0x1000, 32)
        fixture.write_bytes(delayed)
        refuse(tool, reference, fixture, "cannot use delay imports")
        for driver in vendor:
            parity(tool, reference, driver, False)
            parity(tool, reference, driver, True)
    print("HOSTCTL NDIS 5 probe parity passed" +
          (" (including %s)" % ", ".join(v.name for v in vendor) if vendor else ""))


if __name__ == "__main__":
    args = sys.argv[1:]
    if args[:1] == ["selftest"]:
        args = args[1:]
    main(SRC / "build" / "hostctl_test", [Path(a).resolve() for a in args])
