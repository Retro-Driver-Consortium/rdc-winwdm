"""The detector images of WKW120.VXD (design record 0041, section 6).

    python3 installer/mkdetect.py DIR
    python3 installer/mkdetect.py selftest

One tiny PE per name of the VxD's lists, WKD00001.SYS and so on, written
beside WKW120.SYS under System\\WKW120\\ by the installer; the VxD loads
each by _PELDR_LoadModule before any table of its own is registered, so a
refusal with PELDR_ERR_IMAGE_UNDEFINEDIMPORT means the name is absent and a
bind means it is present (0039, section 3.6). The list is
installer/wkw120list.py's, generated from native.csv, so that the images and
the VxD's tables cannot disagree.

Each image is 1024 bytes: the MZ and PE headers and one section table entry
in the first 512 bytes, and one section of 512 bytes holding the import
directory, the lookup and address tables, the hint and name and the module
name. The file alignment is 512, the section alignment 4096, there is no
code and the entry point is 0 (the image is never run); its subsystem and
characteristics are those of the probe's test images (native, version 3.10,
a driver image), which VXDLDR loaded. Its module is the name's own
(ntoskrnl.exe or hal.dll), so the image binds that one name.

The script is freestanding Python: no compiler or linker. Its self-test
parses each image it wrote back, with a reader of its own.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import wkw120list  # noqa: E402

# Offsets inside the section (RVAs are these plus 0x1000).
DESCRIPTOR = 0x00          # one import descriptor and its null terminator (40)
ILT = 0x28                 # the lookup table: one thunk, then 0
IAT = 0x30                 # the address table: one thunk, then 0
HINT_NAME = 0x38           # the hint (2) and the name, then its NUL

FILE_ALIGNMENT = 0x200
SECTION_ALIGNMENT = 0x1000
CHARACTERISTICS = 0x2102   # EXECUTABLE_IMAGE | 32BIT_MACHINE | DLL (a driver)
SUBSYSTEM = 1              # IMAGE_SUBSYSTEM_NATIVE
MACHINE = 0x14C            # IMAGE_FILE_MACHINE_I386


def image(module, name):
    """The 1024 bytes of one detector image."""
    data = bytearray(1024)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x40)
    pe = 0x40
    data[pe:pe + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", data, pe + 4, MACHINE, 1, 0, 0, 0, 0xE0, CHARACTERISTICS)
    opt = pe + 24
    struct.pack_into("<H", data, opt, 0x10B)
    struct.pack_into("<I", data, opt + 0x08, 0x200)          # SizeOfInitializedData
    struct.pack_into("<I", data, opt + 0x1C, 0x10000)        # ImageBase
    struct.pack_into("<II", data, opt + 0x20, SECTION_ALIGNMENT, FILE_ALIGNMENT)
    struct.pack_into("<H", data, opt + 0x28, 3)              # MajorOSVersion
    struct.pack_into("<H", data, opt + 0x2A, 10)             # MinorOSVersion
    struct.pack_into("<H", data, opt + 0x30, 3)              # MajorSubsystemVersion
    struct.pack_into("<H", data, opt + 0x32, 10)             # MinorSubsystemVersion
    struct.pack_into("<I", data, opt + 0x38, 0x2000)         # SizeOfImage
    struct.pack_into("<I", data, opt + 0x3C, FILE_ALIGNMENT)  # SizeOfHeaders
    struct.pack_into("<H", data, opt + 0x44, SUBSYSTEM)
    struct.pack_into("<I", data, opt + 0x48, 0x100000)       # SizeOfStackReserve
    struct.pack_into("<I", data, opt + 0x4C, 0x1000)         # SizeOfStackCommit
    struct.pack_into("<I", data, opt + 0x50, 0x100000)       # SizeOfHeapReserve
    struct.pack_into("<I", data, opt + 0x54, 0x1000)         # SizeOfHeapCommit
    struct.pack_into("<I", data, opt + 0x5C, 16)             # NumberOfRvaAndSizes
    # The import directory (data directory 1).
    struct.pack_into("<II", data, opt + 0x60 + 8, 0x1000, 0x28)
    # The section header, then the section's bytes.
    sect = opt + 0xE0
    data[sect:sect + 8] = b".idata\0\0"
    struct.pack_into("<IIIIIIHHI", data, sect + 8, 0x200, 0x1000, 0x200, FILE_ALIGNMENT,
                     0, 0, 0, 0, 0xC0000040)
    base = FILE_ALIGNMENT
    name = name.encode("ascii")
    module_bytes = module.encode("ascii")
    module_rva = 0x1000 + HINT_NAME + 3 + len(name)
    # The descriptor: the lookup and address tables, and the module name.
    struct.pack_into("<5I", data, base + DESCRIPTOR, 0x1000 + ILT, 0, 0, module_rva, 0x1000 + IAT)
    # The lookup and address tables each hold one thunk, the hint and name.
    struct.pack_into("<II", data, base + ILT, 0x1000 + HINT_NAME, 0)
    struct.pack_into("<II", data, base + IAT, 0x1000 + HINT_NAME, 0)
    data[base + HINT_NAME:base + HINT_NAME + 2] = b"\0\0"
    data[base + HINT_NAME + 2:base + HINT_NAME + 2 + len(name)] = name
    data[base + HINT_NAME + 2 + len(name)] = 0
    # The module name after the hint and name.
    data[base + HINT_NAME + 3 + len(name):base + HINT_NAME + 3 + len(name) + len(module_bytes)] = module_bytes
    data[base + HINT_NAME + 3 + len(name) + len(module_bytes)] = 0
    return bytes(data)


def name_of(number, name):
    return "WKD%05d.SYS" % number


def write(dirpath, rows):
    os.makedirs(dirpath, exist_ok=True)
    with open(os.path.join(dirpath, "WKDUSBD.SYS"), "wb") as f:
        f.write(image("usbd.sys", "USBD_CreateConfigurationRequestEx"))
    for row in rows:
        if not row["detect"]:
            continue        # the level name, which has no detector (0042, 4.2)
        path = os.path.join(dirpath, name_of(row["detect"], row["name"]))
        with open(path, "wb") as f:
            f.write(image(row["module"], row["name"]))


def main(argv):
    if argv[1:] == ["selftest"]:
        return selftest()
    if len(argv) != 2:
        print(__doc__.split("\n\n")[1])
        return 1
    write(argv[1], wkw120list.names())
    return 0


# ------------------------------------------------------------- the reader

class Fault(Exception):
    pass


def u16(data, at):
    if at < 0 or at + 2 > len(data):
        raise Fault("read past the end at %#x" % at)
    return struct.unpack_from("<H", data, at)[0]


def u32(data, at):
    if at < 0 or at + 4 > len(data):
        raise Fault("read past the end at %#x" % at)
    return struct.unpack_from("<I", data, at)[0]


def cstr(data, rva):
    if not 0x1000 <= rva < 0x1000 + FILE_ALIGNMENT:
        raise Fault("string RVA %#x outside the section" % rva)
    at = FILE_ALIGNMENT + rva - 0x1000
    end = data.find(b"\0", at, FILE_ALIGNMENT + FILE_ALIGNMENT)
    if end < 0:
        raise Fault("string at %#x has no end" % rva)
    return data[at:end].decode("ascii")


def parse(data):
    """(module, name) the image imports, with every table in its bytes."""
    if len(data) != 1024 or data[:2] != b"MZ":
        raise Fault("not the 1024 bytes of an MZ image")
    pe = u32(data, 0x3C)
    if data[pe:pe + 4] != b"PE\0\0":
        raise Fault("no PE signature")
    if u16(data, pe + 4) != MACHINE or u16(data, pe + 6) != 1:
        raise Fault("not an x86 image of one section")
    if u16(data, pe + 20) != 0xE0:
        raise Fault("optional header size")
    opt = pe + 24
    if u16(data, opt) != 0x10B:
        raise Fault("not PE32")
    if u32(data, opt + 0x20) != SECTION_ALIGNMENT or u32(data, opt + 0x24) != FILE_ALIGNMENT:
        raise Fault("the alignments")
    if u32(data, opt + 0x3C) != FILE_ALIGNMENT or u32(data, opt + 0x38) != 0x2000:
        raise Fault("the size of the headers or image")
    if u32(data, opt + 0x10) != 0:
        raise Fault("an entry point")
    if u16(data, opt + 0x44) != SUBSYSTEM:
        raise Fault("the subsystem")
    imp_rva, imp_size = u32(data, opt + 0x60 + 8), u32(data, opt + 0x60 + 12)
    if imp_rva != 0x1000 or imp_size != 0x28:
        raise Fault("the import directory")
    ilt, stamp, chain, name_rva, iat = struct.unpack_from("<5I", data, FILE_ALIGNMENT + DESCRIPTOR)
    if stamp or chain or ilt != 0x1000 + ILT or iat != 0x1000 + IAT:
        raise Fault("the descriptor")
    if u32(data, FILE_ALIGNMENT + ILT) != 0x1000 + HINT_NAME or u32(data, FILE_ALIGNMENT + ILT + 4):
        raise Fault("the lookup table")
    if u32(data, FILE_ALIGNMENT + IAT) != 0x1000 + HINT_NAME or u32(data, FILE_ALIGNMENT + IAT + 4):
        raise Fault("the address table")
    if u16(data, FILE_ALIGNMENT + HINT_NAME) != 0:
        raise Fault("the hint")
    imported = cstr(data, 0x1000 + HINT_NAME + 2)
    module = cstr(data, name_rva)
    return module, imported


def selftest():
    import tempfile
    with tempfile.TemporaryDirectory() as t:
        rows = wkw120list.names()
        if any(row["flags"] & wkw120list.W120_HELD for row in rows):
            return "the tracked detector list has a held name"
        write(t, rows)
        synthetic = {"module": "ntoskrnl.exe", "name": "IoTestHeld",
                     "detect": len(rows), "flags": wkw120list.W120_HELD}
        write(t, [synthetic])
        with open(os.path.join(t, name_of(synthetic["detect"], synthetic["name"])), "rb") as f:
            if parse(f.read()) != ("ntoskrnl.exe", "IoTestHeld"):
                return "the synthetic held name has no valid detector"
        with open(os.path.join(t, "WKDUSBD.SYS"), "rb") as f:
            if parse(f.read()) != ("usbd.sys", "USBD_CreateConfigurationRequestEx"):
                return "the class-library detector import is wrong"
        detectors = [r for r in rows if r["detect"]]
        for row in detectors:
            with open(os.path.join(t, name_of(row["detect"], row["name"])), "rb") as f:
                got = parse(f.read())
            if got != (row["module"], row["name"]):
                return "detector %d reads back %r, wanted %r" % (row["detect"], got, (row["module"], row["name"]))
        if [r["detect"] for r in detectors] != list(range(1, len(detectors) + 1)):
            return "the detectors are not numbered 1 to %d" % len(detectors)
        expected = 126 + len(wkw120list.XP_EXTRA)
        if len(detectors) != expected:
            return "the detector count is not %d" % expected
        data, bus = detectors[125:127]
        if (data["module"], data["name"]) != ("ntoskrnl.exe", "MmHighestUserAddress"):
            return "the data import detector must follow the original 125 detectors"
        if (bus["module"], bus["name"]) != ("hal.dll", "HalSetBusData"):
            return "the offset-zero HAL write detector is missing"
        if tuple((row["module"], row["name"]) for row in detectors[126:]) != wkw120list.XP_EXTRA:
            return "the XP-extra detectors are incomplete"
        if len(rows) != len(detectors) + 1 or rows[-1]["detect"] != 0:
            return "the level entry is not last with no detector"
        # An image that is not an x86 PE of one section is refused.
        path = os.path.join(t, name_of(detectors[0]["detect"], detectors[0]["name"]))
        with open(path, "rb") as f:
            data = bytearray(f.read())
        struct.pack_into("<H", data, 0x44, 0x8664)   # a 64-bit machine
        try:
            parse(bytes(data))
        except Fault:
            pass
        else:
            return "the reader took a non-x86 image"
    print("mkdetect selftest passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
