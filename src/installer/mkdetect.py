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


def image(module, name, bind_address=False, *, file_alignment=FILE_ALIGNMENT):
    """The 1024 bytes of one detector image."""
    data = bytearray(2 * file_alignment)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x40)
    pe = 0x40
    data[pe:pe + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", data, pe + 4, MACHINE, 1, 0, 0, 0, 0xE0, CHARACTERISTICS)
    opt = pe + 24
    struct.pack_into("<H", data, opt, 0x10B)
    struct.pack_into("<I", data, opt + 0x08, file_alignment) # SizeOfInitializedData
    struct.pack_into("<I", data, opt + 0x1C, 0x10000)        # ImageBase
    struct.pack_into("<II", data, opt + 0x20, SECTION_ALIGNMENT, file_alignment)
    struct.pack_into("<H", data, opt + 0x28, 3)              # MajorOSVersion
    struct.pack_into("<H", data, opt + 0x2A, 10)             # MinorOSVersion
    struct.pack_into("<H", data, opt + 0x30, 3)              # MajorSubsystemVersion
    struct.pack_into("<H", data, opt + 0x32, 10)             # MinorSubsystemVersion
    struct.pack_into("<I", data, opt + 0x38, 0x2000)         # SizeOfImage
    struct.pack_into("<I", data, opt + 0x3C, file_alignment)  # SizeOfHeaders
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
    struct.pack_into("<IIIIIIHHI", data, sect + 8, file_alignment, 0x1000, file_alignment, file_alignment,
                     0, 0, 0, 0, 0xC0000040)
    base = file_alignment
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
    if bind_address:
        # Export the IAT cell so the VxD can read the bound pointer before
        # publishing its own queue entry. The cell is outside the export range.
        export = 0x100
        functions, names, ordinals = 0x128, 0x12c, 0x130
        dll, symbol = 0x132, 0x13f
        struct.pack_into("<II", data, opt + 0x60, 0x1000 + export, 0x60)
        struct.pack_into("<IIHHIIIIIII", data, base + export, 0, 0, 0, 0,
                         0x1000 + dll, 1, 1, 1, 0x1000 + functions,
                         0x1000 + names, 0x1000 + ordinals)
        struct.pack_into("<IIH", data, base + functions, 0x1000 + IAT, 0x1000 + symbol, 0)
        data[base + dll:base + dll + 12] = b"WKDETECT.SYS"
        data[base + symbol:base + symbol + 16] = b"WkDetectedImport"
    return bytes(data)


def name_of(number, name):
    return "WKD%05d.SYS" % number


# The detectors whose bound import WKW120.VXD reads as the system's own
# routine: the legacy work-item queue, and the critical region pair that the
# 98 Second Edition and Millennium Edition export (record 0109, section 4).
ADDRESS_NAMES = ("KeEnterCriticalRegion", "KeLeaveCriticalRegion")


def exports_address(row):
    return bool(row["flags"] & wkw120list.W120_WORK_QUEUE) or (
        row["module"] == "ntoskrnl.exe" and row["name"] in ADDRESS_NAMES)


# The names RDCCNG.SYS serves for cng.sys on the 98 family (record 0116,
# section 8), in the VxD's order: WKDCNG00.SYS and so on. A bind means that
# another VxD's table serves the name already.
CNG_NAMES = (
    "BCryptCloseAlgorithmProvider", "BCryptCreateHash", "BCryptDecrypt", "BCryptDestroyHash",
    "BCryptDestroyKey", "BCryptEncrypt", "BCryptFinishHash", "BCryptGenerateSymmetricKey",
    "BCryptGetProperty", "BCryptHashData", "BCryptOpenAlgorithmProvider", "BCryptSetProperty")


def write(dirpath, rows):
    os.makedirs(dirpath, exist_ok=True)
    with open(os.path.join(dirpath, "WKDUSBD.SYS"), "wb") as f:
        f.write(image("usbd.sys", "USBD_CreateConfigurationRequestEx"))
    with open(os.path.join(dirpath, "WKDUSBP.SYS"), "wb") as f:
        f.write(image("usbd.sys", "USBD_ParseConfigurationDescriptorEx"))
    with open(os.path.join(dirpath, "WKDSEH3.SYS"), "wb") as f:
        f.write(image("ntoskrnl.exe", "_except_handler3", bind_address=True))
    for number, name in enumerate(CNG_NAMES):
        with open(os.path.join(dirpath, "WKDCNG%02d.SYS" % number), "wb") as f:
            f.write(image("cng.sys", name))
    for row in rows:
        if not row["detect"]:
            continue        # the level name and default replacement have no detectors (0042, 4.2)
        path = os.path.join(dirpath, name_of(row["detect"], row["name"]))
        with open(path, "wb") as f:
            f.write(image(row["module"], row["name"], exports_address(row)))


def write_kmdf(dirpath, rows):
    from mkavstream import address_detector

    write(dirpath, rows)
    with open(os.path.join(dirpath, "WKDREML.SYS"), "wb") as f:
        f.write(address_detector("ntoskrnl.exe", "IoReleaseRemoveLockEx"))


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


def parse(data, bind_address=False, entry=0):
    """Check the tables and return the imported (module, name); bind_address
    for an image exporting its IAT cell, entry for one with code (its RVA)."""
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
    if u32(data, opt + 0x10) != entry:
        raise Fault("wrong entry point")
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
    export, size = struct.unpack_from("<II", data, opt + 0x60)
    if bind_address:
        if (export, size) != (0x1100, 0x60) or u32(data, FILE_ALIGNMENT + 0x128) != 0x1000 + IAT:
            raise Fault("the native address detector does not export its IAT slot")
        if cstr(data, u32(data, FILE_ALIGNMENT + 0x12c)) != "WkDetectedImport":
            raise Fault("the native address detector has the wrong export")
    elif export or size:
        raise Fault("an ordinary detector exports an address")
    return module, imported


def selftest():
    import tempfile
    with tempfile.TemporaryDirectory() as t:
        rows = wkw120list.names()
        held = {r["name"] for r in rows if r["flags"] & wkw120list.W120_HELD}
        expected_held = (set(wkw120list.XP_CONTIGUOUS) | wkw120list.REFUSED_98 |
                         wkw120list.REFUSED_600_98 | {name for _, name in wkw120list.XP98_HELD})
        if held != expected_held:
            return "the detector held names differ: %r" % sorted(held ^ expected_held)
        write(t, rows)
        synthetic = {"module": "ntoskrnl.exe", "name": "IoTestHeld",
                     "detect": max(r["detect"] for r in rows) + 1,
                     "flags": wkw120list.W120_HELD}
        write(t, [synthetic])
        with open(os.path.join(t, name_of(synthetic["detect"], synthetic["name"])), "rb") as f:
            if parse(f.read()) != ("ntoskrnl.exe", "IoTestHeld"):
                return "the synthetic held name has no valid detector"
        with open(os.path.join(t, "WKDUSBD.SYS"), "rb") as f:
            if parse(f.read()) != ("usbd.sys", "USBD_CreateConfigurationRequestEx"):
                return "the class-library detector import is wrong"
        with open(os.path.join(t, "WKDUSBP.SYS"), "rb") as f:
            if parse(f.read()) != ("usbd.sys", "USBD_ParseConfigurationDescriptorEx"):
                return "the parser's class-library detector import is wrong"
        with open(os.path.join(t, "WKDSEH3.SYS"), "rb") as f:
            if parse(f.read(), bind_address=True) != ("ntoskrnl.exe", "_except_handler3"):
                return "the SEH address detector import is wrong"
        for number, name in enumerate(CNG_NAMES):
            with open(os.path.join(t, "WKDCNG%02d.SYS" % number), "rb") as f:
                if parse(f.read()) != ("cng.sys", name):
                    return "a cng.sys detector import is wrong"
        detectors = [r for r in rows if r["detect"]]
        reserved = {r["name"]: (r["detect"], r["flags"]) for r in detectors
                    if r["module"] == "ntoskrnl.exe" and r["name"] in wkw120list.RESERVED_MAPPING_98}
        gate = wkw120list.W120_OPTION | wkw120list.W120_PLATFORM
        if reserved != {
                "MmAllocateMappingAddress": (111, gate),
                "MmFreeMappingAddress": (112, gate),
                "MmMapLockedPagesWithReservedMapping": (113, gate),
                "MmUnmapReservedMapping": (115, gate),
        }:
            return "reserved mapping detectors require stable IDs, the option and platform qualification"
        for row in detectors:
            with open(os.path.join(t, name_of(row["detect"], row["name"])), "rb") as f:
                got = parse(f.read(), bind_address=exports_address(row))
            if got != (row["module"], row["name"]):
                return "detector %d reads back %r, wanted %r" % (row["detect"], got, (row["module"], row["name"]))
        if sorted(r["name"] for r in detectors if exports_address(r) and not
                  r["flags"] & wkw120list.W120_WORK_QUEUE) != ["KeEnterCriticalRegion", "KeLeaveCriticalRegion"]:
            return "the critical region detectors do not export their bound import"
        # The lane's extra XP names follow the late 6.00 names, so that no
        # v1.3 detector (the XP debug, KMDF and late 6.00 numbers) moves.
        lane = [(module, name) for module, name in
                wkw120list.XP_EXTRA[len(wkw120list.LEGACY_XP_EXTRA):]
                if name not in wkw120list.VERSION_600]
        forms = [row[:2] for row in wkw120list.XP98_LATE_FORMS]
        tail = wkw120list.TAIL_600
        xp_pairs = wkw120list.LEGACY_XP_EXTRA + tuple(row[:2] for row in wkw120list.XP98_FORMS)
        xp_pairs += wkw120list.XP98_HELD + tuple(row[:2] for row in wkw120list.XP98_WRAPPERS)
        xp_pairs += wkw120list.XP98_HELD_TAIL
        existing = 126 + len(xp_pairs)
        existing_names = {row["name"] for row in detectors[:existing]}
        expected = [name for name in wkw120list.tier600()
                    if name not in existing_names and name not in wkw120list.LATE_600 + tail]
        end_tier = existing + len(expected)
        end_debug = end_tier + len(wkw120list.XP_DEBUG)
        end_late = end_debug + len(wkw120list.LATE_600)
        end_lane = end_late + len(lane)
        end_forms = end_lane + len(forms)
        if len(detectors) != end_forms + len(tail):
            return "the detector count is not %d" % (end_forms + len(tail))
        if [r["detect"] for r in detectors[:end_debug]] != list(range(1, end_debug + 1)):
            return "the detectors are not numbered 1 to %d" % end_debug
        if [row["name"] for row in detectors[end_tier:end_debug]] != sorted(wkw120list.XP_DEBUG):
            return "the XP debug detectors must follow the 6.00 tier"
        if [row["name"] for row in detectors[end_debug:end_late]] != list(wkw120list.LATE_600) or any(
                row["flags"] != wkw120list.W120_600 or row["module"] != "ntoskrnl.exe" or
                row["library"] != "WKW120.SYS" or row["init"] != "WkW120Initialize"
                for row in detectors[end_debug:end_late]):
            return "the late 6.00 detectors must follow the XP debug detectors"
        if [(row["module"], row["name"]) for row in detectors[end_lane:end_forms]] != forms or any(
                row["flags"] != wkw120list.W120_XP_EXTRA or row["library"] != "WKW120.SYS" or
                row["init"] != "WkW120Initialize" for row in detectors[end_lane:end_forms]):
            return "the record 0090 detectors must follow the extra XP detectors"
        if [row["name"] for row in detectors[end_forms:]] != list(tail) or any(
                row["module"] != "ntoskrnl.exe" or row["library"] != "WKW120.SYS" or
                row["init"] != "WkW120Initialize" or row["flags"] != wkw120list.appended_flags(row["name"])
                for row in detectors[end_forms:]):
            return "the final 6.00 detectors must follow the record 0090 detectors"
        if [row["name"] for row in detectors[existing:end_tier]] != expected or any(
                row["module"] != "ntoskrnl.exe" or row["flags"] != wkw120list.appended_flags(row["name"])
                for row in detectors[existing:end_tier]):
            return "the appended 6.00 detectors differ from their option list"
        if [(row["module"], row["name"]) for row in detectors[end_late:end_lane]] != lane:
            return "the extra XP detectors differ from their inventory"
        data, bus = detectors[125:127]
        if (data["module"], data["name"]) != ("ntoskrnl.exe", "MmHighestUserAddress"):
            return "the data import detector must follow the original 125 detectors"
        if (bus["module"], bus["name"]) != ("hal.dll", "HalSetBusData"):
            return "the offset-zero HAL write detector is missing"
        if tuple((row["module"], row["name"]) for row in detectors[126:existing]) != xp_pairs:
            return "the XP-extra detectors are incomplete"
        if [r["name"] for r in rows if not r["detect"]] != [
                *wkw120list.THREAD_GROUP, "IoIsWdmVersionAvailable", *wkw120list.FORMAT_REPLACEMENTS] or any(
                r["detect"] for r in rows[len(detectors):]):
            return "the thread group, level and replacement entries must have no detector"
        kmdf = sorted((row for row in wkw120list.kmdf_names(rows) if row["detect"]),
                      key=lambda row: row["detect"])
        first = end_debug + 1
        if [row["detect"] for row in kmdf] != list(range(first, first + 25)):
            return "the 25 KMDF detectors must follow the ordinary detectors"
        # The late 6.00 names follow the KMDF detectors, so that no earlier number moves.
        after_late = first + 25 + len(wkw120list.LATE_600)
        if [r["detect"] for r in detectors[end_debug:end_late]] != list(range(first + 25, after_late)):
            return "the late 6.00 detectors must follow the KMDF detectors"
        if [r["detect"] for r in detectors[end_late:]] != list(range(after_late, after_late + len(lane) + len(forms) + len(tail))):
            return "the extra XP, record 0090 and final 6.00 detector numbers must follow the late 6.00 detectors"
        write_kmdf(t, kmdf)
        with open(os.path.join(t, "WKDREML.SYS"), "rb") as f:
            if parse(f.read(), entry=0x1100) != ("ntoskrnl.exe", "IoReleaseRemoveLockEx"):
                return "the KMDF native release detector has the wrong import"
        for row in kmdf:
            with open(os.path.join(t, name_of(row["detect"], row["name"])), "rb") as f:
                if parse(f.read()) != ("ntoskrnl.exe", row["name"]):
                    return "the KMDF detector for %s has the wrong import" % row["name"]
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
