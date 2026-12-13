"""Exercise early NT security import binding with synthetic kernel images.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import struct
from pathlib import Path
from tempfile import TemporaryDirectory

import host_resolve
from wdm_level_surface import _pe_exports

BASE = 0x80100000
ANCHORS = (("Close", 11, 4), ("CreateFile", 19, 44), ("ReadFile", 114, 36), ("WriteFile", 176, 36))


def kernel(path, native_capture=False, native_set=False):
    symbols = [("NtSetSecurityObject", 0x1100)]
    code = bytearray(512)
    table = bytearray(1024)
    target = 150
    for i, (name, slot, args) in enumerate(ANCHORS):
        stub, routine = i * 16, 0x1180 + i * 16
        symbols.extend([("Zw" + name, 0x1000 + stub), ("Nt" + name, routine)])
        code[stub:stub + 14] = (b"\xb8" + struct.pack("<I", slot) +
                                b"\x8d\x54\x24\x04\xcd\x2e\xc2" + bytes((args, 0)))
        struct.pack_into("<I", table, slot * 4, BASE + routine)
    struct.pack_into("<I", table, target * 4, BASE + 0x1100)
    if native_capture:
        symbols.append(("SeCaptureSecurityDescriptor", 0x11c0))
    if native_set:
        symbols.append(("ZwSetSecurityObject", 0x11d0))
    symbols.sort()

    count = len(symbols)
    functions, names, ordinals = 40, 40 + count * 4, 40 + count * 8
    directory = bytearray(ordinals + count * 2)
    struct.pack_into("<IIHHIIIIIII", directory, 0, 0, 0, 0, 0, 0, 1, count, count,
                     0x2000 + functions, 0x2000 + names, 0x2000 + ordinals)
    for i, (name, address) in enumerate(symbols):
        struct.pack_into("<I", directory, functions + i * 4, address)
        struct.pack_into("<I", directory, names + i * 4, 0x2000 + len(directory))
        struct.pack_into("<H", directory, ordinals + i * 2, i)
        directory.extend(name.encode("ascii") + b"\0")

    data = bytearray(512)
    pe, optional = 0x40, 0xe0
    struct.pack_into("<I", data, 0x3c, pe)
    data[pe:pe + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", data, pe + 4, 0x14c, 3, 0, 0, 0, optional, 0x102)
    struct.pack_into("<I", data, pe + 24 + 28, BASE)
    struct.pack_into("<I", data, pe + 24 + 56, 0x4000)
    struct.pack_into("<II", data, pe + 24 + 96, 0x2000, len(directory))
    section = pe + 24 + optional
    for i, (name, payload) in enumerate(((b".text", code), (b".edata", directory), (b".data", table))):
        struct.pack_into("<8sIIII", data, section + 40 * i, name, len(payload), 0x1000 * (i + 1),
                         len(payload), len(data))
        data.extend(payload)
    path.write_bytes(data)
    return len(data) - len(table) + 4 * target, target


def main():
    capture = "ntoskrnl.exe!SeCaptureSecurityDescriptor"
    set_security = "ntoskrnl.exe!ZwSetSecurityObject"
    listed = host_resolve.read_list(Path(__file__).resolve().parents[2] / "scripts/imports/rdcuhlpr-security.allow")
    assert set(listed) == {capture, set_security}
    with TemporaryDirectory() as directory:
        root = Path(directory)
        for system in host_resolve.SYSTEMS:
            folder = root / system
            folder.mkdir()
            _pe_exports(folder / "HAL.DLL", [])
            image = folder / "NTOSKRNL.EXE"
            slot_at, slot = kernel(image, native_capture=system in ("nt351", "nt40"))
            assert host_resolve.security_service_slot(image.read_bytes()) == slot
        where = host_resolve.resolve(root, listed)
        for system, bindings in where.items():
            assert bindings[set_security] == "host", system
            assert bindings[capture] == ("system" if system in ("nt351", "nt40") else "host"), system

        image = root / "nt31" / "NTOSKRNL.EXE"
        slot_at, _ = kernel(image)
        raw = bytearray(image.read_bytes())
        struct.pack_into("<I", raw, slot_at + 4, BASE + 0x1100)
        image.write_bytes(raw)
        assert host_resolve.resolve(root, listed)["nt31"][set_security] is None
        assert host_resolve.security_service_slot(bytes(raw[:slot_at])) is None
        kernel(image, native_capture=True, native_set=True)
        assert host_resolve.resolve(root, listed)["nt31"] == {capture: "system", set_security: "system"}
    print("hsecurity imports: rdcuhlpr security bindings on four NT hosts, ambiguity and native precedence")


if __name__ == "__main__":
    main()
