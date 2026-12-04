"""Build a native PE-loader companion for a routed 98 SE/Me miniport.

Usage: python -B src/installer/wkn51probe.py DRIVER.SYS OUTPUT_DIRECTORY

The companion contains no code or bytes from the driver. Its export
addresses are IAT cells bound by VXDLDR (0044, sections 3.2.1 and 3.3).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import runpy
import struct
import sys

from mkdetect import image, FILE_ALIGNMENT, SECTION_ALIGNMENT

ROOT = Path(__file__).resolve().parents[2]


def required_imports(data):
    parser = runpy.run_path(str(ROOT / "scripts/check-imports.py"))
    pe = parser["Image"](data)
    source = (ROOT / "src/ndis/wkn51.c").read_text(encoding="ascii")
    routed = set(re.findall(r'\bE\("([^"]+)"', source))
    if next(iter(pe.descriptors(13, 32)), None) is not None:
        raise ValueError("routed miniports cannot use delay imports")
    result = set()
    for descriptor in pe.descriptors(1, 20):
        lookup, _, _, module_rva, iat = struct.unpack_from("<5I", data, descriptor)
        module = pe.string(module_rva).lower()
        names = set()
        pe.thunks(lookup or iat, names)
        if module == "ndis.sys" and any(name.startswith("#") for name in names):
            raise ValueError("routed miniports must import NDIS functions by name")
        result.update((module, name) for name in names if module != "ndis.sys" or name not in routed)
    return result


def companion(imports, filename):
    rows = sorted(imports)
    if len(rows) > 65535:
        raise ValueError("too many native imports")
    code = bytearray(len(rows) * 20 + 20)
    pe_rva = SECTION_ALIGNMENT

    def reserve(size):
        code.extend(bytes((-len(code)) % 4))
        offset = len(code)
        code.extend(bytes(size))
        return offset

    def string(value, hint=False):
        offset = len(code)
        if hint:
            code.extend(bytes((-offset) % 2))
            offset = len(code)
            code.extend(b"\0\0")
        code.extend(value.encode("ascii") + b"\0")
        return pe_rva + offset

    addresses = []
    for index, (module, name) in enumerate(rows):
        key = module + "!" + name
        if len(module) > 248 or len(key) > 255 or "!" in module:
            raise ValueError("native import name exceeds the resolver bounds")
        module_rva = string(module)
        value = 0x80000000 | int(name[1:]) if name.startswith("#") else string(name, hint=True)
        lookup = reserve(8)
        iat = reserve(8)
        struct.pack_into("<I", code, lookup, value)
        struct.pack_into("<I", code, iat, value)
        struct.pack_into("<5I", code, index * 20, pe_rva + lookup, 0, 0, module_rva, pe_rva + iat)
        addresses.append((key, pe_rva + iat))

    exports = reserve(40)
    functions = reserve(len(rows) * 4)
    names = reserve(len(rows) * 4)
    ordinals = reserve(len(rows) * 2)
    for index, (name, address) in enumerate(sorted(addresses)):
        name_rva = string(name)
        struct.pack_into("<I", code, functions + index * 4, address)
        struct.pack_into("<I", code, names + index * 4, name_rva)
        struct.pack_into("<H", code, ordinals + index * 2, index)
    struct.pack_into("<IIHH7I", code, exports, 0, 0, 0, 0, string(filename), 1,
                     len(rows), len(rows), pe_rva + functions, pe_rva + names, pe_rva + ordinals)

    # Use the PE headers of a loader detector. The data-only probe never runs.
    header = bytearray(image("ndis.sys", "NdisMRegisterDevice")[:FILE_ALIGNMENT])
    opt = 0x40 + 24
    virtual = len(code)
    code.extend(bytes((-virtual) % FILE_ALIGNMENT))
    struct.pack_into("<I", header, opt + 8, len(code))
    struct.pack_into("<I", header, opt + 0x38, pe_rva + virtual + (-virtual) % SECTION_ALIGNMENT)
    struct.pack_into("<II", header, opt + 0x60, pe_rva + exports, virtual - exports)
    struct.pack_into("<II", header, opt + 0x68, pe_rva, (len(rows) + 1) * 20)
    struct.pack_into("<III", header, opt + 0xE0 + 8, virtual, pe_rva, len(code))
    return header + code


def write(driver, directory):
    name = driver.name + ".W51.SYS"
    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_. -]*\.SYS", driver.name, re.IGNORECASE):
        raise ValueError("use an ASCII .SYS filename")
    result = directory / name
    data = companion(required_imports(driver.read_bytes()), name)
    with result.open("xb") as output:
        output.write(data)
    return result


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    print(write(*map(Path, sys.argv[1:])))
