"""check-imports.py - the import check (docs/roadmap.md, task 0.4).

Each PE image the build produces imports exactly what its tracked list in
scripts/imports names: no import the list lacks, and no row of the list the
image does not import (AGENTS.md, "The rules that define this repository":
each binary imports only what its target system exports). A name a list
lacks is a new dependency on the systems the image loads on, which is the
point of stopping there; a row the image no longer imports would let the
list allow a name nobody has looked at, so it is a fault as well.

The list of an image is scripts/imports/<folder>-<file>.allow, where <folder>
is the name of the folder the image is in, if that list exists, and otherwise
scripts/imports/<file>.allow; both names in lower case. The folder form is for
two images of one name, as NT3/SETUP.EXE and DESKTOP/SETUP.EXE. An image with
no list fails. scripts/imports/README.md gives the format of a list.

The import table and the delay import table are read from the image's bytes,
with no dumper; every table must lie in the bytes the file holds. The check
fails closed: an image that is not an x86 PE32 image (a 16-bit NE program, an
LE VxD, an amd64 image), one it cannot parse, and a list it cannot parse are
failures. What the systems themselves export is not read here: that is
src/qa/check_nt_imports.py's, against export catalogs that are not tracked.

Before any image is read, the reader and the comparison run on cases in
memory, each with the result it must give; if one does not, nothing is
checked and the exit is 1.

    python3 -I -B scripts/check-imports.py [--self-test] [--report]
        [--lists DIR] IMAGE...

--self-test runs the cases only. --report prints each image's imports as the
rows of a list and checks nothing: it is how a list is drafted. --lists reads
the lists from another folder (default: scripts/imports beside this script).
Exit 0 when every image matches its list, 1 otherwise.

Written for this repository, on the approach of rdc-usb-windows's
scripts/check-imports.ps1 (one list per binary, rows MODULE!SYMBOL, the
module matched without case and the name exactly, a binary with no list a
failure): read, no code copied.

Python 3.5 or later, standard library only.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LISTS = os.path.join(HERE, "imports")


class Fault(Exception):
    pass


def u16(data, at):
    if at < 0 or at + 2 > len(data):
        raise Fault("read past the end of the file at {:#x}".format(at))
    return struct.unpack_from("<H", data, at)[0]


def u32(data, at):
    if at < 0 or at + 4 > len(data):
        raise Fault("read past the end of the file at {:#x}".format(at))
    return struct.unpack_from("<I", data, at)[0]


class Image(object):
    """An x86 PE32 image: its headers, sections and data directories."""

    def __init__(self, data):
        self.data = data
        if data[:2] != b"MZ":
            raise Fault("no MZ header")
        pe = u32(data, 0x3C)
        sig = data[pe:pe + 4]
        if sig[:2] in (b"NE", b"LE", b"LX"):
            raise Fault("an {} image, which this check does not read".format(
                sig[:2].decode("ascii")))
        if sig != b"PE\0\0":
            raise Fault("no PE signature")
        machine = u16(data, pe + 4)
        if machine != 0x14C:
            raise Fault("machine {:#x}, not x86".format(machine))
        sections = u16(data, pe + 6)
        option_size = u16(data, pe + 20)
        opt = pe + 24
        if u16(data, opt) != 0x10B or option_size < 96:
            raise Fault("not a PE32 optional header")
        if opt + option_size > len(data):
            raise Fault("the optional header is truncated")
        self.base = u32(data, opt + 28)
        count = u32(data, opt + 92)
        # A count the header has no room for would hide the directories past
        # the room: a fault, not a smaller count.
        if count > (option_size - 96) // 8:
            raise Fault("{} data directories in an optional header with room for {}".format(
                count, (option_size - 96) // 8))
        self.dirs = count
        self.opt = opt
        headers = u32(data, opt + 60)
        # Only the bytes the file holds can be read: a section's raw size,
        # not its virtual size, bounds what an RVA may reach.
        self.spans = [(0, min(headers, len(data)), 0)]
        table = opt + option_size
        for index in range(sections):
            at = table + 40 * index
            if at + 40 > len(data):
                raise Fault("the section table is truncated")
            rva = u32(data, at + 12)
            raw_size = u32(data, at + 16)
            raw = u32(data, at + 20)
            if raw_size and raw + raw_size > len(data):
                raise Fault("section {} is truncated".format(index))
            self.spans.append((rva, raw_size, raw))

    def directory(self, index):
        if index >= self.dirs:
            return 0, 0
        at = self.opt + 96 + 8 * index
        return u32(self.data, at), u32(self.data, at + 4)

    def offset(self, rva, size):
        for start, length, raw in self.spans:
            if start <= rva and rva + size <= start + length:
                return raw + rva - start
        raise Fault("RVA {:#x} (size {}) is not in the file".format(rva, size))

    def string(self, rva):
        for start, length, raw in self.spans:
            if start <= rva < start + length:
                at = raw + rva - start
                end = self.data.find(b"\0", at, raw + length)
                if end < 0:
                    raise Fault("string at RVA {:#x} has no end".format(rva))
                text = self.data[at:end]
                try:
                    return text.decode("ascii")
                except UnicodeDecodeError:
                    raise Fault("string at RVA {:#x} is not ASCII".format(rva))
        raise Fault("string RVA {:#x} is not in the file".format(rva))

    def thunks(self, rva, into, delta=0):
        """Read a null-ended table of 32-bit thunks into the set into; delta
        is taken from each name's address (the image base for the old form of
        the delay import table, whose addresses are VAs)."""
        while True:
            entry = u32(self.data, self.offset(rva, 4))
            if not entry:
                return
            if entry & 0x80000000:
                into.add("#{}".format(entry & 0xFFFF))
            else:
                self.offset(entry - delta, 2)
                into.add(self.string(entry - delta + 2))
            rva += 4

    def descriptors(self, index, size):
        """Yield the offset of each descriptor of directory index, of size
        bytes each, up to the all-zero one; every descriptor, the last
        included, must lie in the directory's declared range."""
        rva, length = self.directory(index)
        if not rva:
            return
        at = rva
        while True:
            if at + size > rva + length:
                raise Fault("directory {} ends at {:#x} before its last descriptor".format(
                    index, rva + length))
            offset = self.offset(at, size)
            if not any(self.data[offset:offset + size]):
                return
            yield offset
            at += size


def imports(data):
    """Return the set of (module in lower case, name or #ordinal) imported."""
    image = Image(data)
    result = set()
    for at in image.descriptors(1, 20):
        lookup, stamp, chain, name, address = struct.unpack_from("<5I", data, at)
        module = image.string(name).lower()
        names = set()
        image.thunks(lookup or address, names)
        if not names:
            result.add((module, None))
        result.update((module, n) for n in names)
    for at in image.descriptors(13, 32):
        fields = struct.unpack_from("<8I", data, at)
        attributes, name, table = fields[0], fields[1], fields[4]
        # Attribute bit 0 clear: the old form, whose fields are VAs.
        delta = 0 if attributes & 1 else image.base
        module = image.string(name - delta).lower()
        names = set()
        image.thunks(table - delta, names, delta)
        if not names:
            result.add((module, None))
        result.update((module, n) for n in names)
    return result


def parse_list(text):
    """Return the set of (module in lower case, name) a list allows."""
    rows = set()
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        row = line.split()[0]
        module, bang, name = row.partition("!")
        if not bang or not module or not name or "!" in name:
            raise Fault("line {}: {!r} is not MODULE!SYMBOL".format(number, row))
        if name.startswith("#") and not (name[1:].isdigit() and name[1:] == str(int(name[1:]))):
            raise Fault("line {}: ordinal {!r} is not decimal".format(number, name))
        key = (module.lower(), name)
        if key in rows:
            raise Fault("line {}: {} is listed twice".format(number, row))
        rows.add(key)
    return rows


def compare(imported, allowed):
    """Return the faults: imports the list lacks, rows not imported."""
    faults = []
    for module, name in sorted(imported, key=lambda k: (k[0], k[1] or "")):
        if name is None:
            faults.append("imports {} by no name: a module with an empty table".format(module))
        elif (module, name) not in allowed:
            faults.append("imports {}!{}, which its list does not hold".format(module, name))
    for module, name in sorted(allowed - imported):
        faults.append("its list holds {}!{}, which it does not import".format(module, name))
    return faults


def list_for(path, lists):
    folder = os.path.basename(os.path.dirname(os.path.abspath(path))).lower()
    name = os.path.basename(path).lower()
    for candidate in (folder + "-" + name + ".allow", name + ".allow"):
        full = os.path.join(lists, candidate)
        if os.path.isfile(full):
            return full
    return None


# --- the cases run before any image is read ---------------------------------

def make_pe(table=None, delay=None, machine=0x14C, cut=0, va=False, dirs=16,
            import_size=None, delay_size=None):
    """Build a small PE32 image in memory. table and delay map a module name
    to its list of names (a str) and ordinals (an int). va writes the delay
    import table in its old form, with VAs; dirs is the header's count of
    data directories; import_size and delay_size replace a directory's size;
    cut takes bytes off the end."""
    data = bytearray(0x400)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x40)
    data[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", data, 0x44, machine, 1)
    struct.pack_into("<H", data, 0x54, 224)
    opt = 0x58
    struct.pack_into("<H", data, opt, 0x10B)
    struct.pack_into("<I", data, opt + 28, 0x10000)
    struct.pack_into("<I", data, opt + 60, 0x200)
    struct.pack_into("<I", data, opt + 92, dirs)
    sect = opt + 224
    # One section: RVA 0x1000, raw at 0x200, 0x200 bytes.
    struct.pack_into("<IIII", data, sect + 8, 0x200, 0x1000, 0x200, 0x200)
    heap = [0x1100]

    def put(blob):
        at = heap[0]
        data[at - 0x1000 + 0x200:at - 0x1000 + 0x200 + len(blob)] = blob
        heap[0] += (len(blob) + 3) & ~3
        return at

    def thunk_table(names, base=0):
        rvas = []
        for item in names:
            if isinstance(item, int):
                rvas.append(0x80000000 | item)
            else:
                rvas.append(base + put(b"\0\0" + item.encode("ascii") + b"\0"))
        return put(struct.pack("<{}I".format(len(rvas) + 1), *(rvas + [0])))

    if table:
        descs = []
        for module, names in table.items():
            descs.append((thunk_table(names), put(module.encode("ascii") + b"\0")))
        blob = b"".join(struct.pack("<5I", t, 0, 0, n, t) for t, n in descs) + bytes(20)
        size = len(blob) if import_size is None else import_size
        struct.pack_into("<II", data, opt + 96 + 8, 0x1000, size)
        data[0x200:0x200 + len(blob)] = blob
    if delay:
        base = 0x10000 if va else 0
        descs = []
        for module, names in delay.items():
            descs.append((base + thunk_table(names, base), base + put(module.encode("ascii") + b"\0")))
        blob = b"".join(struct.pack("<8I", 0 if va else 1, n, 0, 0, t, 0, 0, 0)
                        for t, n in descs) + bytes(32)
        at = put(blob)
        size = len(blob) if delay_size is None else delay_size
        struct.pack_into("<II", data, opt + 96 + 8 * 13, at, size)
    if cut:
        del data[-cut:]
    return bytes(data)


def outcome(function):
    try:
        return function()
    except Fault:
        return "fault"


def self_test():
    """Run the cases; return the number that gave the wrong result."""
    ne = bytearray(make_pe())
    ne[0x40:0x44] = b"NE\0\0"
    le = bytearray(make_pe())
    le[0x40:0x44] = b"LE\0\0"
    cases = [
        ("named and ordinal imports",
         lambda: imports(make_pe({"NTOSKRNL.exe": ["IoCreateDevice", 7]})),
         {("ntoskrnl.exe", "IoCreateDevice"), ("ntoskrnl.exe", "#7")}),
        ("two modules",
         lambda: len(imports(make_pe({"hal.dll": ["KfRaiseIrql"], "ntoskrnl.exe": ["KeBugCheck"]}))), 2),
        ("no import table", lambda: imports(make_pe()), set()),
        ("delay imports are read",
         lambda: imports(make_pe({"a.dll": ["F"]}, delay={"B.DLL": ["G"]})),
         {("a.dll", "F"), ("b.dll", "G")}),
        ("the old form of delay imports: names and ordinals",
         lambda: imports(make_pe(delay={"B.DLL": ["G", 3]}, va=True)),
         {("b.dll", "G"), ("b.dll", "#3")}),
        ("more directories than the header has room for fail",
         lambda: outcome(lambda: imports(make_pe({"a.dll": ["F"]}, dirs=17))), "fault"),
        ("a truncated optional header fails",
         lambda: outcome(lambda: imports(make_pe()[:0x58 + 100])), "fault"),
        ("an import directory too small for one descriptor fails",
         lambda: outcome(lambda: imports(make_pe({"a.dll": ["F"]}, import_size=1))), "fault"),
        ("an import directory that ends before its terminator fails",
         lambda: outcome(lambda: imports(make_pe({"a.dll": ["F"]}, import_size=20))), "fault"),
        ("an empty delay import table is a fault of the comparison",
         lambda: len(compare(imports(make_pe({"A.dll": ["F"]}, delay={"B.dll": []})), {("a.dll", "F")})), 1),
        ("an empty delay import table of the old form, the same",
         lambda: len(compare(imports(make_pe({"A.dll": ["F"]}, delay={"B.dll": []}, va=True)), {("a.dll", "F")})), 1),
        ("a delay import directory that ends before its terminator fails",
         lambda: outcome(lambda: imports(make_pe(delay={"b.dll": ["G"]}, delay_size=32))), "fault"),
        ("an NE image fails", lambda: outcome(lambda: imports(bytes(ne))), "fault"),
        ("an LE image fails", lambda: outcome(lambda: imports(bytes(le))), "fault"),
        ("an amd64 image fails", lambda: outcome(lambda: imports(make_pe(machine=0x8664))), "fault"),
        ("no MZ fails", lambda: outcome(lambda: imports(b"ZM" + bytes(0x3FE))), "fault"),
        ("a truncated file fails",
         lambda: outcome(lambda: imports(make_pe({"a.dll": ["F"]}, cut=0x100))), "fault"),
        ("a list: rows, comments, notes",
         lambda: parse_list("# c\r\n\r\nHAL.dll!KfRaiseIrql  a note\r\nntoskrnl.exe!#12\r\n"),
         {("hal.dll", "KfRaiseIrql"), ("ntoskrnl.exe", "#12")}),
        ("a row with no module fails", lambda: outcome(lambda: parse_list("!F\r\n")), "fault"),
        ("a row with no bang fails", lambda: outcome(lambda: parse_list("F\r\n")), "fault"),
        ("a hexadecimal ordinal fails", lambda: outcome(lambda: parse_list("a.dll!#0x10\r\n")), "fault"),
        ("an ordinal with a leading zero fails", lambda: outcome(lambda: parse_list("a.dll!#012\r\n")), "fault"),
        ("a row twice fails", lambda: outcome(lambda: parse_list("A.DLL!F\r\na.dll!F\r\n")), "fault"),
        ("a match", lambda: compare({("a.dll", "F")}, {("a.dll", "F")}), []),
        ("an import not listed", lambda: len(compare({("a.dll", "F"), ("a.dll", "G")}, {("a.dll", "F")})), 1),
        ("a row not imported", lambda: len(compare({("a.dll", "F")}, {("a.dll", "F"), ("a.dll", "G")})), 1),
        ("the name is held to its case",
         lambda: len(compare(imports(make_pe({"A.DLL": ["f"]})), parse_list("a.dll!F\r\n"))), 2),
        ("the module is matched without case",
         lambda: compare(imports(make_pe({"A.DLL": ["F"]})), parse_list("a.Dll!F\r\n")), []),
    ]
    wrong = 0
    for title, run, expected in cases:
        try:
            got = run()
        except Exception as error:
            got = "exception {!r}".format(error)
        if got != expected:
            wrong += 1
            print("self-test FAILED: {}: got {!r}, expected {!r}".format(title, got, expected))
    print("self-test: {} cases, {} wrong".format(len(cases), wrong))
    return wrong


def main(argv):
    args = list(argv)
    report = "--report" in args
    only_test = "--self-test" in args
    args = [a for a in args if a not in ("--report", "--self-test")]
    lists = LISTS
    if "--lists" in args:
        at = args.index("--lists")
        if at + 1 >= len(args):
            print("check-imports: --lists needs a folder")
            return 1
        lists = args[at + 1]
        del args[at:at + 2]
    bad_options = [a for a in args if a.startswith("--")]
    if bad_options:
        print("check-imports: unknown option " + bad_options[0])
        return 1
    if self_test():
        return 1
    if only_test:
        return 0
    if not args:
        print("check-imports: no image named")
        return 1
    failed = 0
    for path in args:
        try:
            with open(path, "rb") as handle:
                found = imports(handle.read())
        except (OSError, IOError, Fault) as error:
            print("FAIL {}: {}".format(path, error))
            failed += 1
            continue
        if report:
            print("# " + path)
            for module, name in sorted(found, key=lambda k: (k[0], k[1] or "")):
                print("{}!{}".format(module, name))
            continue
        listed = list_for(path, lists)
        if listed is None:
            print("FAIL {}: no list in {}".format(path, lists))
            failed += 1
            continue
        try:
            with open(listed, "rb") as handle:
                allowed = parse_list(handle.read().decode("ascii"))
        except (OSError, IOError, UnicodeDecodeError, Fault) as error:
            print("FAIL {}: list {}: {}".format(path, os.path.basename(listed), error))
            failed += 1
            continue
        faults = compare(found, allowed)
        for fault in faults:
            print("FAIL {}: {}".format(path, fault))
        if faults:
            failed += 1
        else:
            print("ok   {}: {} imports, list {}".format(path, len(found), os.path.basename(listed)))
    print("check-imports: {} images, {} failed".format(len(args), failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
