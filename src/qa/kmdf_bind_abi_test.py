"""Static bind-ABI checks of a built WDF01000.SYS (design record 0101,
section 3): the WDF_LIBRARY_INFO the library hands the loader and the
WDFVERSION its clients' tables are filled from, read from the linked image
with its linker map.

- WDF_LIBRARY_INFO: Size 32 (x86) or 56 (amd64); LibraryCommission, LibraryDecommission,
  LibraryRegisterClient and LibraryUnregisterClient each the address of the
  function of that name the map gives, each covered by a base relocation;
  Version {1, 11, 7600}, so that LibraryRegisterClient's minor check refuses a
  1.13 client (minor 13 > 11) before it writes anything (question 783 (a)).
- WDFVERSION: Size and FuncCount as the KMDF 1.17 headers give them (the
  library's own table, 444 entries), so that a 1.9 client (396) and a 1.11
  client (432) take the count switch's released sizes.

Run with no image built: skipped. The run-time bind cases (a 396 and a 432
client bound, 438 refused with the tables untouched, the CLIENT_INFO) run on
the library's own bind routines in src/qa/kmdf_bind_test.cpp (make check).

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""

from pathlib import Path
import re
import runpy
import struct
import sys

SRC = Path(__file__).resolve().parents[1]
PE = runpy.run_path(str(SRC.parent / "scripts/check-imports.py"))
FUNCTIONS = ("LibraryCommission", "LibraryDecommission",
             "LibraryRegisterClient", "LibraryUnregisterClient")
LIBRARY_VERSION = (1, 11, 7600)
FUNC_COUNT_1_17 = 444
CLIENT_COUNTS = {"1.9": 396, "1.11": 432, "1.13": 438}


def map_symbols(text):
    """Public names and their virtual addresses (with the image base)."""
    symbols = {}
    for line in text.splitlines():
        m = re.match(r"^\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{8,16})\b", line, re.I)
        if m:
            symbols.setdefault(m.group(1), int(m.group(2), 16))
    return symbols


class Image(PE["Image"]):
    def __init__(self, data):
        super().__init__(data)
        self.prefix = "" if self.wide else "_"
        self.pointer_fmt = "Q" if self.wide else "I"
        self.info_size = 56 if self.wide else 32
        self.version_offset = 5 * self.step
        rva, size = self.directory(5)
        o = self.offset(rva, size)
        end = o + size
        kind = 10 if self.wide else 3   # DIR64 or HIGHLOW
        self.relocs = set()
        while o < end:
            if end - o < 8:
                raise ValueError("truncated relocation block")
            page, block = struct.unpack_from("<II", data, o)
            if block < 8 or block % 2 or block > end - o:
                raise ValueError("invalid relocation block size")
            for entry, in struct.iter_unpack("<H", data[o + 8:o + block]):
                if entry >> 12 == kind:
                    self.relocs.add(page + (entry & 0xFFF))
            o += block

    def is_code(self, va):
        rva = va - self.base
        return any(start <= rva < end for start, end in self.executable)

    def read(self, va, fmt):
        return struct.unpack_from(fmt, self.data, self.offset(va - self.base, struct.calcsize(fmt)))


def check(image, symbols):
    faults = []
    info = symbols.get(image.prefix + "WdfLibraryInfo")
    if info is None:
        return ["the map names no WdfLibraryInfo"]
    size, = image.read(info, "<I")
    pointers = image.read(info + image.step, "<4" + image.pointer_fmt)
    major, minor, build = image.read(info + image.version_offset, "<3I")
    if size != image.info_size:
        faults.append("WDF_LIBRARY_INFO.Size is %d, expected %d" % (size, image.info_size))
    for k, (name, pointer) in enumerate(zip(FUNCTIONS, pointers)):
        if image.wide:
            wanted = symbols.get(name)
        else:
            matches = [v for s, v in symbols.items() if re.fullmatch(r"_%s@\d+" % name, s)]
            wanted = matches[0] if len(matches) == 1 else None
        if pointer != wanted or not image.is_code(pointer):
            faults.append("WDF_LIBRARY_INFO.%s is %#x, the map gives %r" % (name, pointer, wanted))
        if info + image.step * (k + 1) - image.base not in image.relocs:
            faults.append("WDF_LIBRARY_INFO.%s has no base relocation" % name)
    if (major, minor, build) != LIBRARY_VERSION:
        faults.append("WDF_LIBRARY_INFO.Version is %r, not %r" % ((major, minor, build), LIBRARY_VERSION))
    if not minor < 13:
        faults.append("a 1.13 client would pass the library's minor check")
    version = symbols.get(image.prefix + "WdfVersion")
    if version is None:
        return faults + ["the map names no WdfVersion"]
    vsize, count = image.read(version, "<2I")
    if count != FUNC_COUNT_1_17 or vsize != 8 + image.step * count:
        faults.append("WDFVERSION Size %d FuncCount %d, not %d and %d"
                      % (vsize, count, 8 + image.step * FUNC_COUNT_1_17, FUNC_COUNT_1_17))
    for k in range(min(count, FUNC_COUNT_1_17)):
        slot = version + 8 + image.step * k
        pointer, = image.read(slot, "<" + image.pointer_fmt)
        if not image.is_code(pointer) or slot - image.base not in image.relocs:
            faults.append("WDFVERSION.Functions[%d] is %#x, not a relocated code address" % (k, pointer))
            break
    for name, clients in CLIENT_COUNTS.items():
        if clients > count:
            faults.append("a %s client (%d) exceeds the table (%d)" % (name, clients, count))
    return faults


def self_test():
    """The reader's own cases on a synthetic image."""
    assert map_symbols(" 0003:000008d8       _WdfLibraryInfo            000688d8     version.obj") == \
        {"_WdfLibraryInfo": 0x688d8}
    assert map_symbols(" 0001:0004b100       _LibraryRegisterClient@12  0005c100 f   version.obj") == \
        {"_LibraryRegisterClient@12": 0x5c100}


def main(argv):
    self_test()
    if argv == ["selftest"]:
        return max(check_path(SRC / ("build/kmdf/%s/WDF01000.SYS" % arch), False)
                   for arch in ("x86", "amd64"))
    return check_path(Path(argv[0]) if argv else SRC / "build/kmdf/x86/WDF01000.SYS", bool(argv))


def check_path(image_path, required):
    map_path = image_path.with_suffix(".map")
    if not image_path.exists() or not map_path.exists():
        if required:
            print("FAIL %s or its map does not exist" % image_path)
            return 1
        print("kmdf_bind_abi_test: no WDF01000.SYS and map built; skipped")
        return 0
    data = image_path.read_bytes()
    symbols = map_symbols(map_path.read_text(encoding="ascii", errors="replace"))
    image = Image(data)
    faults = check(image, symbols)
    if not faults:
        # Altered copies are caught: the version raised to 1.13, a size changed.
        info = symbols[image.prefix + "WdfLibraryInfo"]
        for at, value in ((info + image.version_offset + 4, 13), (info, image.info_size + 4)):
            altered = bytearray(data)
            struct.pack_into("<I", altered, image.offset(at - image.base, 4), value)
            if not check(Image(bytes(altered)), symbols):
                faults.append("an altered copy (%#x = %d) passes" % (at, value))
    for fault in faults:
        print("FAIL " + fault)
    if not faults:
        print("kmdf_bind_abi_test: WDF_LIBRARY_INFO (%d bytes, 1.11.7600, four relocated entry points) "
              "and WDFVERSION (%d entries of %d bytes) as the loader and clients expect"
              % (image.info_size, FUNC_COUNT_1_17, image.step))
    return 1 if faults else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
