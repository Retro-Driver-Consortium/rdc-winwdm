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
images that share a name, such as NT3/SETUP.EXE and setup/95/SETUP.EXE. An image with
no list fails. The NT3 wizards use the lists for the NT3 folder.
scripts/imports/README.md gives the format of a list.

The import table and the delay import table are read from the image's bytes,
with no dumper, from a PE32 (x86) or a PE32+ (x64) image (design record 0088,
section 3: the x64 loader stubs; their 8-byte thunks and optional header are
read as the format gives them, and the relocated IAT jump check, an x86 form,
does not apply); every table must lie in the bytes the file holds. Two other
forms are read too (docs/roadmap.md, question 123):

- a 16-bit NE program (the Win16 programs of WIN3): its imports are the
  relocation records of its segments that name an imported ordinal or name,
  each with its module from the module reference table, written MODULE!#n
  or MODULE!NAME, the module in lower case, as the PE rows are;
- an LE VxD (WINWDM.386 and the W1xx.386 targets): a VxD has no import
  table; what it takes from the system are the VMM's and the other VxDs'
  services, each called by int 20h followed by a dword holding the device id
  in its high word and the service number in its low word (bit 15, the jump
  bit of VxDJmp, set apart). Every int 20h whose dword follows it in an
  executable object is read as one, written vxd-DDDD!SSSS, both four
  lower-case hexadecimal digits, but where a fixup of the image writes any
  of its six bytes: those are the bytes of an instruction whose relocated
  address holds CD 20 (design record 0025, section 5), since a VxD call's
  dword is never relocated, and where the int 20h is the low half of the
  displacement of a near call or jump (E8 or E9 before it) that lands in the
  same object: a backward one of under 64 KB (FF FF after the int 20h), a
  forward one of 64 KB to 8 MB whose target another E8 or E9 also reaches,
  or a backward one of 64 KB to 8 MB whose target another E8 or E9 also
  reaches and the linker's map beside the image (X.map for X.386, JWlink's)
  names as a symbol of that object, and where the instructions decoded from
  the nearest map symbol before it start one at the E8 or E9; with no map
  no backward one is. A forward one under 64 KB (service word 0000) is taken
  so only on the same terms as that backward one. The linker
  resolves such a branch with no fixup, and anything else is still read as a
  call; the limit is in near_branch(). The fixups are the internal
  references of the fixup record table; a record of another form fails.
  An LE image that names an imported module fails, since its fixups to it are not read.
  For WKW120.VXD the CONFIGMG hook targets are also dependencies. They are
  read from the immediate service number passed to Hook_Device_Service.

The check fails closed: an LX image, an image of any machine but x86 and x64,
an image it cannot parse, and a list it cannot parse are failures. Lists naming systems are also checked against their tracked export catalogs.

Before any image is read, the reader and the comparison run on cases in
memory, each with the result it must give; if one does not, nothing is
checked and the exit is 1.

    python3 -I -B scripts/check-imports.py [--self-test] [--report]
        [--lists DIR] [--nt3-variant plain] IMAGE...

--self-test runs the cases only. --report prints each image's imports as the
rows of a list and checks nothing: it is how a list is drafted. --lists reads
the lists from another folder (default: scripts/imports beside this script).
--nt3-variant defaults to plain.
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
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LISTS = os.path.join(HERE, "imports")
NT3_WIZARDS = ("setup.exe", "info.exe", "uninst.exe", "ntsvc.exe")
SYSTEMS_98 = {"w98fe", "w98se", "me"}

# These existing class/host images use the NT or WINWDM backends. Their
# separately scoped lists predate the native 98-family import rule.
LEGACY_OBJECT_LISTS = {
    "ks.sys.allow", "stream.sys.allow", "wdmhost.sys.allow",
    "win95-ks.sys.allow", "win95-portcls.sys.allow",
}

# Only documented, module-specific ordinal aliases belong here.
KNOWN_ORDINAL_ALIASES = {("comctl32.dll", 17): "InitCommonControls"}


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
    """An x86 PE32 or x64 PE32+ image: its headers, sections and data
    directories. The two formats differ in the optional header's layout, the
    width of the image base and of the import thunks, and the relocation
    kinds (design record 0088, section 4)."""

    def __init__(self, data):
        self.data = data
        if data[:2] != b"MZ":
            raise Fault("no MZ header")
        pe = u32(data, 0x3C)
        sig = data[pe:pe + 4]
        if sig[:2] == b"LX":
            raise Fault("an LX image, which this check does not read")
        if sig != b"PE\0\0":
            raise Fault("no PE signature")
        machine = u16(data, pe + 4)
        if machine not in (0x14C, 0x8664):
            raise Fault("machine {:#x}, not x86 or x64".format(machine))
        self.wide = machine == 0x8664
        self.step = 8 if self.wide else 4
        sections = u16(data, pe + 6)
        option_size = u16(data, pe + 20)
        opt = pe + 24
        magic = 0x20B if self.wide else 0x10B
        # The data directory table starts at 96 (PE32) or 112 (PE32+).
        self.table = 112 if self.wide else 96
        if u16(data, opt) != magic or option_size < self.table:
            raise Fault("not a PE32+ optional header" if self.wide else "not a PE32 optional header")
        if opt + option_size > len(data):
            raise Fault("the optional header is truncated")
        if self.wide:
            self.base = struct.unpack_from("<Q", data, opt + 24)[0]
        else:
            self.base = u32(data, opt + 28)
        count = u32(data, opt + self.table - 4)
        # A count the header has no room for would hide the directories past
        # the room: a fault, not a smaller count.
        if count > (option_size - self.table) // 8:
            raise Fault("{} data directories in an optional header with room for {}".format(
                count, (option_size - self.table) // 8))
        self.dirs = count
        self.opt = opt
        headers = u32(data, opt + 60)
        # Only the bytes the file holds can be read: a section's raw size,
        # not its virtual size, bounds what an RVA may reach.
        self.spans = [(0, min(headers, len(data)), 0)]
        self.executable = []
        self.sections = {}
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
            self.sections[bytes(data[at:at + 8])] = (u32(data, at + 8), raw_size, raw)
            self.spans.append((rva, raw_size, raw))
            if u32(data, at + 36) & 0x20000000:
                self.executable.append((rva, rva + raw_size))

    def directory(self, index):
        if index >= self.dirs:
            return 0, 0
        at = self.opt + self.table + 8 * index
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
        """Collect names for a caller that does not need the IAT slot order."""
        into.update(self.thunk_names(rva, delta))

    def thunk_names(self, rva, delta=0):
        """Yield names from a null-ended table of import lookups (4-byte
        thunks in PE32, 8-byte in PE32+, whose ordinal flag is bit 63)."""
        while True:
            if self.wide:
                entry = struct.unpack_from("<Q", self.data, self.offset(rva, 8))[0]
                flag = entry >> 63
                entry &= 0x7FFFFFFFFFFFFFFF
                if not flag and entry >> 31:
                    raise Fault("import name RVA {:#x} out of range".format(entry))
                if flag and entry >> 16:
                    raise Fault("ordinal thunk with bits above the ordinal set: {:#x}".format(entry))
            else:
                entry = u32(self.data, self.offset(rva, 4))
                flag = entry >> 31
                entry &= 0x7FFFFFFF
            if not entry and not flag:
                return
            if flag:
                yield "#{}".format(entry & 0xFFFF)
            else:
                self.offset(entry - delta, 2)
                yield self.string(entry - delta + 2)
            rva += self.step

    def import_slots(self):
        """Yield (module and symbol, IAT RVA) for normal and delay imports."""
        for at in self.descriptors(1, 20):
            lookup, stamp, chain, name, address = struct.unpack_from("<5I", self.data, at)
            yield from self.module_slots(name, lookup or address, address, 0)
        for at in self.descriptors(13, 32):
            attributes, name, _, address, table, _, _, _ = struct.unpack_from("<8I", self.data, at)
            # Attribute bit 0 clear means the old form, whose fields are VAs.
            delta = 0 if attributes & 1 else self.base
            yield from self.module_slots(name - delta, table - delta,
                                         address - delta if address else 0, delta)

    def module_slots(self, name, table, address, delta):
        module = self.string(name).lower()
        empty = True
        for index, symbol in enumerate(self.thunk_names(table, delta)):
            empty = False
            yield (module, symbol), address + self.step * index if address else None
        if empty:
            yield (module, None), None

    def highlow_relocations(self):
        """Yield the RVAs of x86 absolute addresses adjusted by the loader.
        A PE32+ image's code reaches its IAT RIP-relatively, with no
        relocation, so it has none of these."""
        if self.wide:
            return
        rva, length = self.directory(5)
        if not length:
            return
        at = self.offset(rva, length)
        end = at + length
        while at < end:
            if end - at < 8:
                raise Fault("truncated base relocation block")
            page, size = struct.unpack_from("<II", self.data, at)
            if size < 8 or size % 2 or at + size > end:
                raise Fault("invalid base relocation block size")
            entries = iter(range(at + 8, at + size, 2))
            for entry in entries:
                word = u16(self.data, entry)
                kind = word >> 12
                if kind == 3:  # IMAGE_REL_BASED_HIGHLOW
                    yield page + (word & 0xfff)
                elif kind == 4:  # HIGHADJ consumes the following word.
                    if next(entries, None) is None:
                        raise Fault("truncated HIGHADJ relocation")
            at += size

    def indirect_import_branches(self, slots):
        """Yield (instruction RVA, import) for relocated x86 IAT jumps and calls.
        A PE32+ image's code reaches its IAT by RIP-relative FF 15 and FF 25 with
        no relocation: every such pair of bytes in an executable section whose
        target is an IAT slot is read as one (a false reading needs the bytes and
        an exact slot address, and fails the check, the safe way)."""
        if self.wide:
            for start, end in self.executable:
                at = self.offset(start, end - start)
                limit = at + (end - start) - 5
                for opcode in (b"\xff\x15", b"\xff\x25"):
                    pos = self.data.find(opcode, at, limit)
                    while pos >= 0:
                        rva = start + pos - at
                        target = rva + 6 + struct.unpack_from("<i", self.data, pos + 2)[0]
                        key = slots.get(target)
                        if key:
                            yield rva, key
                        pos = self.data.find(opcode, pos + 1, limit)
            return
        for operand in self.highlow_relocations():
            if not any(start <= operand - 2 and operand + 4 <= end
                       for start, end in self.executable):
                continue
            at = self.offset(operand - 2, 6)
            if self.data[at:at + 2] not in (b"\xff\x25", b"\xff\x15"):
                continue
            key = slots.get(u32(self.data, at + 2) - self.base)
            if key:
                yield operand - 2, key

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


def new_header(data):
    if data[:2] != b"MZ":
        raise Fault("no MZ header")
    at = u32(data, 0x3C)
    return at, data[at:at + 2]


def ne_imports(data, ne):
    """The (module, name or #ordinal) a 16-bit NE image imports through its
    segments' relocation records."""
    count = u16(data, ne + 0x1C)
    segtab = ne + u16(data, ne + 0x22)
    modref = ne + u16(data, ne + 0x28)
    names = ne + u16(data, ne + 0x2A)
    nmods = u16(data, ne + 0x1E)
    shift = u16(data, ne + 0x32)
    # The whole of both tables must lie in the file, not only what is read of them.
    if segtab + 8 * count > len(data):
        raise Fault("the segment table is truncated")
    if modref + 2 * nmods > len(data):
        raise Fault("the module reference table is truncated")

    def pascal(at):
        if at >= len(data):
            raise Fault("a name past the end of the file at {:#x}".format(at))
        length = data[at]
        if at + 1 + length > len(data):
            raise Fault("a name past the end of the file at {:#x}".format(at))
        try:
            return data[at + 1:at + 1 + length].decode("ascii")
        except UnicodeDecodeError:
            raise Fault("a name at {:#x} is not ASCII".format(at))

    def module(index):
        if not 1 <= index <= nmods:
            raise Fault("module reference {} of {}".format(index, nmods))
        return pascal(names + u16(data, modref + 2 * (index - 1))).lower()

    result = set()
    for i in range(count):
        entry = segtab + 8 * i
        sector, length, flags = u16(data, entry), u16(data, entry + 2), u16(data, entry + 4)
        if not flags & 0x0100 or not sector:
            continue
        at = (sector << shift) + (length or 0x10000)
        records = u16(data, at)
        for r in range(records):
            rec = at + 2 + 8 * r
            if rec + 8 > len(data):
                raise Fault("relocation records past the end of the file")
            kind = data[rec + 1] & 3
            if kind == 1:
                result.add((module(u16(data, rec + 4)), "#{}".format(u16(data, rec + 6))))
            elif kind == 2:
                result.add((module(u16(data, rec + 4)), pascal(names + u16(data, rec + 6))))
    return result


# The bytes an LE fixup of each source type writes (the LE format's source
# types: byte, 16-bit selector, 16:16 pointer, 16-bit offset, 16:32 pointer,
# 32-bit offset, 32-bit self-relative offset).
LE_SOURCE_BYTES = {0x00: 1, 0x02: 2, 0x03: 4, 0x05: 2, 0x06: 6, 0x07: 4, 0x08: 4}


def le_fixed(data, le, npages):
    """{page: [(offset, bytes)]}: where in each page (1-based) the image's
    fixups write, the offset page-relative and possibly negative (a fixup
    that begins in the page before). Only internal references are read: an
    LE image that imports nothing has no other kind; any other form fails."""
    fpt_off, frt_off = u32(data, le + 0x68), u32(data, le + 0x6C)
    if not fpt_off and not frt_off:
        return {}
    fpt, frt = le + fpt_off, le + frt_off
    if not fpt_off or not frt_off or fpt + 4 * (npages + 1) > len(data):
        raise Fault("the fixup page table is missing or truncated")
    result = {}
    for page in range(1, npages + 1):
        start, end = u32(data, fpt + 4 * (page - 1)), u32(data, fpt + 4 * page)
        at, stop = frt + start, frt + end
        if end < start or stop > len(data):
            raise Fault("the fixups of page {} lie outside the file".format(page))
        while at < stop:
            if at + 2 > stop:
                raise Fault("a fixup record of page {} is cut off".format(page))
            source, flags = data[at], data[at + 1]
            at += 2
            size = LE_SOURCE_BYTES.get(source & 0x0F)
            if size is None or source & ~0x2F or flags & ~0x50:
                raise Fault("a fixup record of a form this check does not read ({:#04x} {:#04x})".format(source, flags))
            if source & 0x20:
                count = data[at]
                at += 1
            else:
                count = 0
                offsets = [struct.unpack_from("<h", data, at)[0]]
                at += 2
            at += 2 if flags & 0x40 else 1
            if source & 0x0F != 0x02:
                at += 4 if flags & 0x10 else 2
            if source & 0x20:
                if at + 2 * count > stop:
                    raise Fault("a fixup record of page {} is cut off".format(page))
                offsets = [struct.unpack_from("<h", data, at + 2 * i)[0] for i in range(count)]
                at += 2 * count
            if at > stop:
                raise Fault("a fixup record of page {} is cut off".format(page))
            for offset in offsets:
                result.setdefault(page, []).append((offset, size))
    return result


def branch_targets(code):
    """Each target in CODE of an E8 or E9 byte followed by a 32-bit
    displacement that lands inside CODE, with the offsets of those bytes."""
    result = {}
    for found in re.finditer(b"[\xe8\xe9]", bytes(code)):
        at = found.start()
        if at + 5 > len(code):
            break
        target = at + 5 + struct.unpack_from("<i", code, at + 1)[0]
        if 0 <= target < len(code):
            result.setdefault(target, []).append(at)
    return result


# An x86-32 instruction length decoder, for the boundary evidence of a
# backward branch candidate (near_branch): the one- and two-byte opcode
# maps of the Intel SDM, volume 2, appendix A, with ModRM, SIB,
# displacement and immediate sizes, and the operand- and address-size
# prefixes, and int 20h with the dword that follows it in a VxD as one
# instruction. An opcode it does not know ends the decoding with no answer.

X86_PREFIXES = {0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65, 0x66, 0x67, 0xF0, 0xF2, 0xF3}


def x86_modrm_length(code, at, addr16):
    """Bytes of the ModRM byte at AT and what follows it (SIB, displacement)."""
    if at >= len(code):
        return None
    m = code[at]
    mod, rm = m >> 6, m & 7
    if mod == 3:
        return 1
    if addr16:
        if mod == 0:
            return 3 if rm == 6 else 1
        return 2 if mod == 1 else 3
    n = 1
    if rm == 4:
        if at + 1 >= len(code):
            return None
        n += 1
        if mod == 0 and (code[at + 1] & 7) == 5:
            return n + 4
    if mod == 0:
        return n + 4 if rm == 5 else n
    return n + (1 if mod == 1 else 4)


def x86_one_byte(op):
    """(has ModRM, immediate kind) for a one-byte opcode, or None. Immediate
    kinds: 0 none, 'b' 1, 'w' 2, 'z' 2 or 4, 'a' address, 'p' far pointer,
    'e' 2+1 (enter), 'f' F6/F7 group."""
    if op < 0x40:
        low = op & 7
        if op in (0x0F, 0x26, 0x2E, 0x36, 0x3E):
            return None
        if low < 4:
            return (True, 0)
        if low == 4:
            return (False, 'b')
        if low == 5:
            return (False, 'z')
        return (False, 0)
    if op < 0x60:
        return (False, 0)
    table = {
        0x60: (False, 0), 0x61: (False, 0), 0x62: (True, 0), 0x63: (True, 0),
        0x68: (False, 'z'), 0x69: (True, 'z'), 0x6A: (False, 'b'), 0x6B: (True, 'b'),
        0x80: (True, 'b'), 0x81: (True, 'z'), 0x82: (True, 'b'), 0x83: (True, 'b'),
        0x9A: (False, 'p'), 0xA8: (False, 'b'), 0xA9: (False, 'z'),
        0xC0: (True, 'b'), 0xC1: (True, 'b'), 0xC2: (False, 'w'), 0xC3: (False, 0),
        0xC4: (True, 0), 0xC5: (True, 0), 0xC6: (True, 'b'), 0xC7: (True, 'z'),
        0xC8: (False, 'e'), 0xC9: (False, 0), 0xCA: (False, 'w'), 0xCB: (False, 0),
        0xCC: (False, 0), 0xCD: (False, 'b'), 0xCE: (False, 0), 0xCF: (False, 0),
        0xD4: (False, 'b'), 0xD5: (False, 'b'), 0xD6: (False, 0), 0xD7: (False, 0),
        0xE8: (False, 'z'), 0xE9: (False, 'z'), 0xEA: (False, 'p'), 0xEB: (False, 'b'),
        0xF1: (False, 0), 0xF4: (False, 0), 0xF5: (False, 0), 0xF6: (True, 'f'), 0xF7: (True, 'f'),
        0xFE: (True, 0), 0xFF: (True, 0),
    }
    if op in table:
        return table[op]
    if 0x6C <= op <= 0x6F or 0x90 <= op <= 0x99 or 0x9B <= op <= 0x9F or 0xA4 <= op <= 0xA7 \
            or 0xAA <= op <= 0xAF or 0xEC <= op <= 0xEF or 0xF8 <= op <= 0xFD:
        return (False, 0)
    if 0x70 <= op <= 0x7F or 0xB0 <= op <= 0xB7 or 0xE0 <= op <= 0xE7:
        return (False, 'b')
    if 0xB8 <= op <= 0xBF:
        return (False, 'z')
    if 0x84 <= op <= 0x8F or 0xD0 <= op <= 0xD3 or 0xD8 <= op <= 0xDF:
        return (True, 0)
    if 0xA0 <= op <= 0xA3:
        return (False, 'a')
    return None


def x86_two_byte(op):
    """(has ModRM, immediate kind) for 0F OP, or None."""
    if 0x80 <= op <= 0x8F:
        return (False, 'z')
    if op in (0x06, 0x08, 0x09, 0x0B, 0x30, 0x31, 0x32, 0x33, 0x77, 0xA0, 0xA1, 0xA2, 0xA8, 0xA9, 0xAA) \
            or 0xC8 <= op <= 0xCF:
        return (False, 0)
    if op in (0x70, 0x71, 0x72, 0x73, 0xA4, 0xAC, 0xBA, 0xC2, 0xC4, 0xC5, 0xC6):
        return (True, 'b')
    if op <= 0x03 or 0x10 <= op <= 0x17 or 0x18 <= op <= 0x1F or 0x20 <= op <= 0x23 or 0x28 <= op <= 0x2F \
            or 0x40 <= op <= 0x6F or 0x74 <= op <= 0x76 or 0x7E <= op <= 0x7F or 0x90 <= op <= 0x9F \
            or op in (0xA3, 0xA5, 0xAB, 0xAD, 0xAF, 0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xBB,
                      0xBC, 0xBD, 0xBE, 0xBF, 0xC0, 0xC1, 0xC3, 0xC7) or 0xD0 <= op <= 0xFE:
        return (True, 0)
    return None


def x86_length(code, at):
    """The length of the x86-32 instruction at AT, or None when it is not one
    this decoder knows."""
    start, op16, addr16 = at, False, False
    while at < len(code) and code[at] in X86_PREFIXES:
        if code[at] == 0x66:
            op16 = True
        if code[at] == 0x67:
            addr16 = True
        at += 1
        if at - start > 4:
            return None
    if at >= len(code):
        return None
    op = code[at]
    at += 1
    if op == 0xCD and at < len(code) and code[at] == 0x20 and at - 1 == start:
        # A VxD service call (VMMCall, VxDCall, VxDJmp): int 20h and the
        # dword of its device and service, six bytes (DDK vmm.h, VxDCall).
        return 6 if start + 6 <= len(code) else None
    if op == 0x0F:
        if at >= len(code):
            return None
        kind = x86_two_byte(code[at])
        at += 1
    else:
        kind = x86_one_byte(op)
    if kind is None:
        return None
    has_modrm, imm = kind
    reg = None
    if has_modrm:
        if at >= len(code):
            return None
        reg = (code[at] >> 3) & 7
        n = x86_modrm_length(code, at, addr16)
        if n is None:
            return None
        at += n
    z = 2 if op16 else 4
    if imm == 'b':
        at += 1
    elif imm == 'w':
        at += 2
    elif imm == 'z':
        at += z
    elif imm == 'a':
        at += 2 if addr16 else 4
    elif imm == 'p':
        at += z + 2
    elif imm == 'e':
        at += 3
    elif imm == 'f':
        if reg in (0, 1):
            at += 1 if op == 0xF6 else z
    if at > len(code):
        return None
    return at - start


def x86_starts_at(code, origin, site):
    """Whether linear decoding from ORIGIN starts an instruction exactly at
    SITE; None when an opcode is not known first."""
    at = origin
    while at < site:
        n = x86_length(code, at)
        if n is None:
            return None
        at += n
    return at == site


def near_branch(code, at, targets=None, symbols=None):
    """True when the CD 20 at AT is the low half of the 32-bit displacement of
    a near call or jump (E8 or E9 just before it) that lands inside the object:
    the linker resolves such a branch with no fixup, and a layout can make its
    displacement read CD 20.

    A backward branch is taken so when the two bytes after CD 20 are FF FF, the
    service word FFFF that no VxD has. A backward candidate of 64 KB to 8 MB
    (service words 7F80h to 7FFEh with the jump bit, a byte match alone not
    being an instruction boundary) is a branch only when SYMBOLS, the
    object's symbol offsets from the linker's map, holds its target, the
    instructions decoded from the nearest symbol at or before the E8 or E9
    start one there (x86_starts_at), and as a forward one below. A forward one
    under 64 KB (service word 0000) is held to the same. Any other candidate, forward or backward, is
    treated as a branch only when its displacement is at least 64 KB and
    less than 8 MB either way,
    its target is inside the object, and a different E8 or E9 byte in the
    object has a signed 32-bit displacement to the same target (TARGETS is
    branch_targets(CODE), made when not given). Otherwise the candidate is
    retained as a VxD call.

    The scan does not validate instruction boundaries or check the
    corroborating bytes for fixups. A genuine int 20h can still be mistaken
    for a branch if it meets these conditions: one of service 1 to 7Fh whose
    preceding E8 or E9 byte ends another instruction (an immediate, or a
    displacement such as [ebp-18h]); one of service 0 only if the decoding from
    its map symbol is also misled, by data or a jump into an instruction. No list is consulted, since a list must
    not decide what an instruction is."""
    if at < 1 or code[at - 1] not in (0xE8, 0xE9) or at + 6 > len(code):
        return False
    disp = struct.unpack_from("<i", code, at)[0]
    target = at + 4 + disp
    if not 0 <= target < len(code):
        return False
    if code[at + 2:at + 4] == bytes((0xFF, 0xFF)):
        return True
    # A forward branch under 64 KB reads as service 0000, which many devices
    # have: it takes what a backward one takes.
    near = 0 <= disp < 0x10000 and code[at + 2:at + 4] == bytes(2)
    if not (near or 0x10000 <= disp < 0x800000 or -0x800000 <= disp < -0x10000):
        return False
    if near or disp < 0:
        if symbols is None or target not in symbols:
            return False
        origins = [s for s in symbols if s <= at - 1]
        if not origins or not x86_starts_at(code, max(origins), at - 1):
            return False
    if targets is None:
        targets = branch_targets(code)
    return any(other != at - 1 for other in targets.get(target, ()))


def map_symbols(text):
    """The symbol offsets of a JWlink map, {object number: {offset}}, from its
    memory map lines "OOOO:XXXXXXXX[*+] name"."""
    result = {}
    for line in text.splitlines():
        found = re.match(r"([0-9a-fA-F]{4}):([0-9a-fA-F]{8})[*+ ] +\S", line)
        if found:
            result.setdefault(int(found.group(1), 16), set()).add(int(found.group(2), 16))
    return result


def le_imports(data, le, hook_targets=False, symbols=None):
    """The (vxd-DDDD, SSSS) services an LE VxD calls or hooks; SYMBOLS, when
    given, the linker map's symbol offsets by object number (map_symbols)."""
    if u32(data, le + 0x74):
        raise Fault("an LE image that imports modules, which this check does not read")
    npages, psize = u32(data, le + 0x14), u32(data, le + 0x28)
    objtab, nobj, pagetab = le + u32(data, le + 0x40), u32(data, le + 0x44), le + u32(data, le + 0x48)
    datapages = u32(data, le + 0x80)
    last = u32(data, le + 0x2C)
    if not psize or last > psize:
        raise Fault("page size {} with a last page of {}".format(psize, last))
    fixed = le_fixed(data, le, npages)
    result = set()
    for k in range(nobj):
        entry = objtab + 24 * k
        flags, first, count = u32(data, entry + 8), u32(data, entry + 12), u32(data, entry + 16)
        if not flags & 0x0004:
            continue
        code = bytearray()
        written = set()
        for p in range(count):
            page = first + p
            if not 1 <= page <= npages:
                raise Fault("object {} names page {} of {}".format(k + 1, page, npages))
            at = pagetab + 4 * (page - 1)
            if at + 4 > len(data):
                raise Fault("the object page table is truncated")
            number = (data[at] << 16) | (data[at + 1] << 8) | data[at + 2]
            if data[at + 3]:
                raise Fault("page {} has type {:#x}, not a page of the file".format(page, data[at + 3]))
            if not 1 <= number <= npages:
                raise Fault("page {} names page {} of the file, of {}".format(page, number, npages))
            start = datapages + (number - 1) * psize
            size = last if number == npages and last else psize
            if start + size > len(data):
                raise Fault("page {} past the end of the file".format(number))
            for offset, length in fixed.get(page, ()):
                written.update(range(len(code) + offset, len(code) + offset + length))
            code += data[start:start + size]
        targets = None
        at = code.find(b"\xcd\x20")
        while at >= 0:
            if targets is None and code[at - 1:at] in (b"\xe8", b"\xe9"):
                targets = branch_targets(code)
            if at + 6 <= len(code) and not written.intersection(range(at, at + 6)) \
                    and not near_branch(code, at, targets, None if symbols is None else symbols.get(k + 1, set())):
                service, device = struct.unpack_from("<HH", code, at + 2)
                result.add(("vxd-{:04x}".format(device), "{:04x}".format(service & 0x7FFF)))
                # WKW120 loads EAX with the service and ESI with its
                # HOOK_PROC entry immediately before Hook_Device_Service.
                if (hook_targets and (device, service) == (1, 0x90) and at >= 10
                        and code[at - 10] == 0xb8 and code[at - 5] == 0xbe
                        and not written.intersection(range(at - 10, at - 5))):
                    target, owner = struct.unpack_from("<HH", code, at - 9)
                    if owner == 0x33:  # CONFIGMG
                        result.add(("vxd-{:04x}".format(owner), "{:04x}".format(target)))
            at = code.find(b"\xcd\x20", at + 1)
    return result


def imports(data, hook_targets=False, symbols=None):
    """Return the set of (module in lower case, name or #ordinal) imported."""
    head, sig = new_header(data)
    if sig == b"NE":
        return ne_imports(data, head)
    if sig == b"LE":
        return le_imports(data, head, hook_targets, symbols)
    result = {key for key, _ in Image(data).import_slots()}
    # Keep lists by name when a documented ordinal denotes the same export.
    return {(module, KNOWN_ORDINAL_ALIASES.get((module, int(name[1:])), name)
             if name is not None and name.startswith("#") else name)
            for module, name in result}


def parse_list(text, data_imports=None):
    """Return the set of (module in lower case, name) a list allows."""
    rows = set()
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        row, *notes = line.split(None, 2)
        module, bang, name = row.partition("!")
        if not bang or not module or not name or "!" in name:
            raise Fault("line {}: {!r} is not MODULE!SYMBOL".format(number, row))
        if module.lower().startswith("vxd-") and not (
                len(module) == 8 and len(name) == 4 and all(c in "0123456789abcdef" for c in module[4:] + name)):
            raise Fault("line {}: {!r} is not vxd-DDDD!SSSS in lower-case hexadecimal".format(number, row))
        if name.startswith("#") and not (name[1:].isdigit() and name[1:] == str(int(name[1:]))):
            raise Fault("line {}: ordinal {!r} is not decimal".format(number, name))
        key = (module.lower(), name)
        if key in rows:
            raise Fault("line {}: {} is listed twice".format(number, row))
        rows.add(key)
        if notes and notes[0] == "DATA":
            if len(notes) != 2 or module.lower().startswith("vxd-") or name.startswith("#"):
                raise Fault("line {}: DATA requires a named PE import and a reason".format(number))
            if data_imports is not None:
                data_imports.add(key)
    return rows


def object_type_import(key):
    module, name = key
    return (module == "ntoskrnl.exe" and name is not None and
            (name.endswith("ObjectType") or name in ("PsThreadType", "PsProcessType")))


def check_data_imports(data, found, declared, systems, list_name):
    """Check DATA slots and reject branches to them, independent of loader values."""
    if new_header(data)[1] != b"PE":
        if declared:
            raise Fault("DATA rows require a PE image")
        return
    if SYSTEMS_98.intersection(systems) or (not systems and list_name not in LEGACY_OBJECT_LISTS):
        missing = sorted(key for key in found - declared if object_type_import(key))
        if missing:
            raise Fault("object type imports require DATA and a reason: " +
                        ", ".join("{}!{}".format(*key) for key in missing))
    if not declared:
        return
    image = Image(data)
    slots = {}
    for key, address in image.import_slots():
        if key in declared:
            if address is None:
                raise Fault("DATA import {}!{} has no IAT slot".format(*key))
            image.offset(address, image.step)
            slots[address] = key
    if slots and not image.wide and not image.directory(5)[1]:
        raise Fault("DATA import bindings cannot be checked without base relocations")
    for rva, key in image.indirect_import_branches(slots):
        raise Fault("DATA import {}!{} has an IAT branch at RVA {:#x}".format(*key, rva))


def list_systems(text):
    systems = []
    for line in text.splitlines():
        line = line.strip()
        if re.match(r"^#\s*systems", line, re.IGNORECASE) and not line.startswith("# systems: "):
            raise Fault("malformed systems line")
        if line.startswith("# systems:"):
            if systems:
                raise Fault("systems line repeated")
            systems = line[len("# systems:"):].split()
            if not systems or len(set(systems)) != len(systems):
                raise Fault("empty or repeated system")
            for system in systems:
                if not system or any(c not in "abcdefghijklmnopqrstuvwxyz0123456789-" for c in system):
                    raise Fault("invalid system " + system)
    return systems


def list_own(text):
    """The modules of an "# own: " line: this project's own export libraries,
    whose rows no system catalog holds; each is held to its exports by the
    generator that writes its importers' tables."""
    own = []
    for line in text.splitlines():
        line = line.strip()
        if re.match(r"^#\s*own", line, re.IGNORECASE) and not line.startswith("# own: "):
            raise Fault("malformed own line")
        if line.startswith("# own: "):
            if own:
                raise Fault("own line repeated")
            own = line[len("# own: "):].split()
            if not own or len(set(own)) != len(own):
                raise Fault("empty or repeated own module")
            for module in own:
                if not re.fullmatch(r"[a-z0-9_]+\.sys", module):
                    raise Fault("invalid own module " + module)
    return own


HOSTED_NOTE = re.compile(r"(?<![\w-])hosted:(\S*)(?:\s+(\S+))?")
ROUTE_NAME = re.compile(r"[a-z0-9][a-z0-9-]*")


def list_hosted(text):
    """The rows whose notes carry "hosted: <route>[,<route>...]": a name a
    route of this project supplies to the image on the systems the route
    serves, where those systems' own catalogs lack it (design record 0101,
    section 5). Returns {(module in lower case, name): (route, ...)}."""
    hosted = {}
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        row, *rest = line.split(None, 1)
        notes = rest[0] if rest else ""
        marks = re.findall(r"(?<![\w-])hosted\s*:", notes, re.IGNORECASE)
        if not marks:
            continue
        found = HOSTED_NOTE.findall(notes)
        if len(marks) != 1 or len(found) != 1 or found[0][0] or not found[0][1]:
            raise Fault("line {}: malformed hosted note (hosted: <route>[,<route>...])".format(number))
        routes = found[0][1].split(",")
        if len(set(routes)) != len(routes) or not all(ROUTE_NAME.fullmatch(r) for r in routes):
            raise Fault("line {}: empty, repeated or invalid route in hosted note".format(number))
        module, _, name = row.partition("!")
        if module.lower().startswith("vxd-") or name.startswith("#"):
            raise Fault("line {}: a hosted row must be a named PE import".format(number))
        hosted[(module.lower(), name)] = tuple(routes)
    return hosted


def parse_route(text, where):
    """A route listing: one "# serves: <system> ..." line naming the systems
    the route serves, then the MODULE!SYMBOL rows its resolver table holds."""
    serves, names = None, set()
    for line in text.splitlines():
        line = line.strip()
        if re.match(r"^#\s*serves\s*:", line, re.IGNORECASE):
            if not line.startswith("# serves: ") or serves is not None:
                raise Fault("malformed or repeated serves line in " + where)
            serves = line[len("# serves: "):].split()
            if not serves or len(set(serves)) != len(serves) or not all(
                    re.fullmatch(r"[a-z0-9-]+", s) for s in serves):
                raise Fault("empty, repeated or invalid system in " + where)
            continue
        if not line or line.startswith("#"):
            continue
        module, bang, name = line.partition("!")
        if not bang or not module or not name or len(line.split()) != 1 or "!" in name:
            raise Fault("malformed route row {!r} in {}".format(line, where))
        key = (module.lower(), name)
        if key in names:
            raise Fault("route row {} repeated in {}".format(line, where))
        names.add(key)
    if serves is None:
        raise Fault("no serves line in " + where)
    return frozenset(serves), names


def disk_routes(root):
    def read(route):
        path = os.path.join(root, "routes", route + ".names")
        if not os.path.isfile(path):
            return None
        with open(path, "rb") as handle:
            return parse_route(handle.read().decode("ascii"), path)
    return read


def check_systems(rows, systems, catalog, own=(), hosted=None, routes=None):
    """catalog(system, filename) returns names, or None for a missing file.
    A row of a module in own is not held to the catalogs. A hosted row
    (hosted maps a row to its routes; routes(route) returns (serves, names)
    or None) is held, for each system a named route serves, to every such
    route's listing instead of the system's catalog, and to the catalog for
    every other system."""
    hosted = hosted or {}
    listings = {}
    for key, named in sorted(hosted.items()):
        if key not in rows:
            raise Fault("hosted note on a row the list does not hold: {}!{}".format(*key))
        if key[0] in own:
            raise Fault("an own module's row cannot be hosted: {}!{}".format(*key))
        for route in named:
            if route not in listings:
                listing = routes(route) if routes else None
                if listing is None:
                    raise Fault("no listing for route " + route)
                listings[route] = listing
    for system in systems:
        for module, name in sorted(rows):
            if module in own:
                continue
            serving = [r for r in hosted.get((module, name), ()) if system in listings[r][0]]
            if serving:
                for route in serving:
                    if (module, name) not in listings[route][1]:
                        raise Fault("route {} serves {} but lacks {}!{}".format(route, system, module, name))
                continue
            files = {"usbd.sys": "usbd.exp", "ks.sys": "ks.exp",
                     "ntoskrnl.exe": "ntoskrnl.exp", "hal.dll": "hal.exp"}
            filename = files.get(module)
            names = catalog(system, filename) if filename else None
            # Prefer module-qualified catalogs when they have replaced the
            # inferred 9x string runs (design record 0044, section 3.6).
            if names is None and system in ("w98fe", "w98se", "me") and module in ("ntoskrnl.exe", "hal.dll"):
                names = catalog(system, "ntkern.exp")
            if names is None:
                raise Fault("{} has no catalog for {}".format(system, module))
            if name not in names:
                raise Fault("{} lacks {}!{}".format(system, module, name))


def disk_catalog(root):
    def read(system, filename):
        path = os.path.join(root, "systems", system, filename)
        if not os.path.isfile(path):
            return None
        with open(path, "rb") as handle:
            lines = handle.read().decode("ascii").splitlines()
        names = set()
        for line in lines:
            if not line or line.startswith("#"):
                continue
            if len(line.split()) != 1 or "!" in line or line in names:
                raise Fault("malformed catalog " + path)
            names.add(line)
        return names
    return read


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


def list_names(path, wide=False):
    folder = os.path.basename(os.path.dirname(os.path.abspath(path))).lower()
    name = os.path.basename(path).lower()
    parts = os.path.normcase(os.path.abspath(path)).lower().replace("\\", "/").split("/")
    levels = ("95", "98-me", "nt4", "nt-x86", "nt-x64")
    if name == "setup.exe" and parts[-4:-2] == ["build", "setup"] and folder in levels:
        return ("desktop-setup.exe.allow",)
    if name == "wdmhostf.sys":
        return ("wdmhost.sys.allow",)
    if name in NT3_WIZARDS and folder == "nt3":
        return ("nt3-" + name + ".allow",)
    names = (folder + "-" + name + ".allow", name + ".allow")
    if not wide:
        return names
    amd64 = ("x64-" + name + ".allow", name + ".amd64.allow")
    if name in ("wdf01000.sys", "wkwdfh.sys", "wkwdfb.sys"):
        return amd64
    return amd64 + names


def list_for(path, lists, wide=False):
    for candidate in list_names(path, wide):
        full = os.path.join(lists, candidate)
        if os.path.isfile(full):
            return full
    return None


# --- the cases run before any image is read ---------------------------------

def make_pe(table=None, delay=None, machine=0x14C, cut=0, va=False, dirs=16,
            import_size=None, delay_size=None):
    """Build a small PE32 image (PE32+ for machine 0x8664) in memory. table and delay map a module name
    to its list of names (a str) and ordinals (an int). va writes the delay
    import table in its old form, with VAs; dirs is the header's count of
    data directories; import_size and delay_size replace a directory's size;
    cut takes bytes off the end."""
    data = bytearray(0x400)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x40)
    data[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", data, 0x44, machine, 1)
    wide = machine == 0x8664
    first = 112 if wide else 96
    struct.pack_into("<H", data, 0x54, first + 128)
    opt = 0x58
    struct.pack_into("<H", data, opt, 0x20B if wide else 0x10B)
    if wide:
        struct.pack_into("<Q", data, opt + 24, 0x10000)
    else:
        struct.pack_into("<I", data, opt + 28, 0x10000)
    struct.pack_into("<I", data, opt + 60, 0x200)
    struct.pack_into("<I", data, opt + first - 4, dirs)
    sect = opt + first + 128
    step = 8 if wide else 4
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
                rvas.append((1 << (step * 8 - 1)) | item)
            else:
                rvas.append(base + put(b"\0\0" + item.encode("ascii") + b"\0"))
        return put(struct.pack("<{}{}".format(len(rvas) + 1, "Q" if wide else "I"),
                               *(rvas + [0])))

    if table:
        descs = []
        for module, names in table.items():
            descs.append((thunk_table(names), put(module.encode("ascii") + b"\0")))
        blob = b"".join(struct.pack("<5I", t, 0, 0, n, t) for t, n in descs) + bytes(20)
        size = len(blob) if import_size is None else import_size
        struct.pack_into("<II", data, opt + first + 8, 0x1000, size)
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
        struct.pack_into("<II", data, opt + first + 8 * 13, at, size)
    if cut:
        del data[-cut:]
    return bytes(data)


def make_data_pe(name, branch=False):
    """Build a relocated reference or an altered copy with an IAT jump."""
    data = bytearray(make_pe({"ntoskrnl.exe": [name]}))
    image = Image(data)
    _, slot = next(image.import_slots())
    sect = image.opt + 224
    struct.pack_into("<I", data, sect + 36, 0x60000020)
    struct.pack_into("<II", data, image.opt + 96 + 5 * 8, 0x1080, 12)
    struct.pack_into("<IIHH", data, 0x280, 0x1000, 12, 0x3042, 0)
    struct.pack_into("<2sI", data, 0x240, b"\xff\x25" if branch else b"\x8b\x0d",
                     image.base + slot)
    return bytes(data)


def make_data_pe64(name, branch=False):
    """The PE32+ form of make_data_pe: a RIP-relative load of the IAT slot, or an altered copy
    with a RIP-relative jump through it."""
    data = bytearray(make_pe({"ntoskrnl.exe": [name]}, machine=0x8664))
    image = Image(data)
    _, slot = next(image.import_slots())
    struct.pack_into("<I", data, image.opt + 240 + 36, 0x60000020)
    rva = 0x1040
    at = rva - 0x1000 + 0x200
    code = b"\xff\x25" if branch else b"\x8b\x0d"
    data[at:at + 6] = code + struct.pack("<i", slot - (rva + 6))
    return bytes(data)


def make_ne(relocs, modules=("KERNEL", "USER"), cut=0):
    """A small NE image: one segment of 16 bytes with relocation records,
    each (kind, module index, ordinal or name); kind 1 an imported ordinal,
    2 an imported name."""
    data = bytearray(0x400)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x40)
    ne = 0x40
    data[ne:ne + 2] = b"NE"
    names = bytearray(b"\0")
    offsets = []
    for m in modules:
        offsets.append(len(names))
        names += bytes([len(m)]) + m.encode("ascii")
    name_at = {}
    for kind, _, target in relocs:
        if kind == 2 and target not in name_at:
            name_at[target] = len(names)
            names += bytes([len(target)]) + target.encode("ascii")
    struct.pack_into("<H", data, ne + 0x1C, 1)
    struct.pack_into("<H", data, ne + 0x1E, len(modules))
    struct.pack_into("<H", data, ne + 0x22, 0x40)
    struct.pack_into("<H", data, ne + 0x28, 0x50)
    struct.pack_into("<H", data, ne + 0x2A, 0x60)
    struct.pack_into("<H", data, ne + 0x32, 4)
    struct.pack_into("<HHHH", data, ne + 0x40, 0x20, 16, 0x0100, 16)
    for i, off in enumerate(offsets):
        struct.pack_into("<H", data, ne + 0x50 + 2 * i, off)
    data[ne + 0x60:ne + 0x60 + len(names)] = names
    at = 0x200 + 16
    struct.pack_into("<H", data, at, len(relocs))
    for i, (kind, index, target) in enumerate(relocs):
        value = target if kind == 1 else name_at[target]
        struct.pack_into("<BBHHH", data, at + 2 + 8 * i, 3, kind, 0, index, value)
    if cut:
        del data[-cut:]
    return bytes(data)


def make_le(code, executable=True, imported=0, entry=(0, 0, 1, 0), psize=0x1000, last=None, pad=0,
            fixups=None, fixup_end=None):
    """A small LE image: one object of one page holding code; entry is its
    object page table entry, psize and last the header's page sizes, pad
    zero bytes added at the end, so that a page the header names lies in the file.
    fixups, when given, are the page's fixup records (bytes), after the
    object page table; fixup_end, when given, is the page's end in its table."""
    data = bytearray(0x400)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x80)
    le = 0x80
    data[le:le + 2] = b"LE"
    for off, val in ((0x14, 1), (0x28, psize), (0x2C, len(code) if last is None else last), (0x40, 0xC4), (0x44, 1),
                     (0x48, 0xC4 + 24), (0x74, imported), (0x80, 0x200)):
        struct.pack_into("<I", data, le + off, val)
    struct.pack_into("<6I", data, le + 0xC4, 0x1000, 0, 0x2045 if executable else 0x2043, 1, 1, 0)
    data[le + 0xC4 + 24:le + 0xC4 + 28] = bytes(entry)
    if fixups is not None:
        fpt = 0xC4 + 28
        struct.pack_into("<II", data, le + 0x68, fpt, fpt + 8)
        struct.pack_into("<II", data, le + fpt, 0, len(fixups) if fixup_end is None else fixup_end)
        data[le + fpt + 8:le + fpt + 8 + len(fixups)] = fixups
    data[0x200:0x200 + len(code)] = code
    return bytes(data[:0x200 + len(code)]) + bytes(pad)


def ne_moved(table, back):
    """An intact NE image with no relocations whose segment table (table
    "seg") or module reference table ("mod") is moved to the last back
    bytes of the file, which are zero."""
    data = bytearray(make_ne([], modules=("KERNEL",)))
    data += bytes(back)
    struct.pack_into("<H", data, 0x40 + (0x22 if table == "seg" else 0x28), len(data) - back - 0x40)
    return bytes(data)


def outcome(function):
    try:
        return function()
    except Fault:
        return "fault"


CALLS = b"\x90\xcd\x20\x0e\x00\x01\x00\x90\xcd\x20\x46\x81\x01\x00\xc3"


def forward(op, high, corroborated):
    """An LE image whose call or jump OP at offset 15 has the displacement
    HIGH:20CDh. The bytes after OP encode an apparent int 20h for device 4489h
    with service HIGH; when CORROBORATED, another call at offset 40 reaches the
    same target."""
    disp = (high << 16) | 0x20CD
    target = 20 + disp
    code = bytearray(CALLS + bytes((op,)) + struct.pack("<I", disp) + bytes((0x89, 0x44, 0x24, 0x10)))
    code += bytes(40 - len(code))
    if corroborated:
        code += bytes((0xE8,)) + struct.pack("<i", target - 45)
    code += bytes(target + 16 - len(code))
    return make_le(bytes(code), psize=len(code), pad=0)


def backward(op, high, corroborated, mapped=True, before=b""):
    """An LE image whose call or jump OP at offset 1E000h has the displacement
    HIGH:20CDh, HIGH of FF80h to FFFEh, a branch back past 64 KB. The bytes
    after OP encode an apparent int 20h for device 4489h with service HIGH
    (its jump bit set apart); when CORROBORATED, another call at offset 40
    reaches the same target; BEFORE, instructions that end just before OP, the
    decoding reaching their first byte. Returns the
    image and, when MAPPED, the map's symbols with the target among them,
    else no map."""
    at = 0x1E000
    disp = struct.unpack("<i", struct.pack("<I", (high << 16) | 0x20CD))[0]
    target = at + 5 + disp
    assert 45 < target < at
    code = bytearray(CALLS)
    code += bytes(40 - len(code))
    code += bytes((0xE8,)) + struct.pack("<i", (target - 45) if corroborated else 0x100)
    code += bytes(at - len(code))
    if before:
        code[at - len(before):at] = before
    code += bytes((op,)) + struct.pack("<i", disp) + bytes((0x89, 0x44, 0x24, 0x10))
    code += bytes(16)
    symbols = map_symbols("0001:{:08x}  _Target\n0001:00000000* _Start\n".format(target)) if mapped else None
    return make_le(bytes(code), psize=len(code), pad=0), symbols


def cng_backward(before):
    """backward(E8, FFFEh, corroborated, mapped, BEFORE) as imports' arguments."""
    image, symbols = backward(0xE8, 0xFFFE, True, before=before)
    return image, False, symbols


def self_test():
    """Run the cases; return the number that gave the wrong result."""
    lx = bytearray(make_pe())
    lx[0x40:0x44] = b"LX\0\0"
    calls = b"\x90\xcd\x20\x0e\x00\x01\x00\x90\xcd\x20\x46\x81\x01\x00\xc3"
    two = {("vxd-0001", "000e"), ("vxd-0001", "0146")}
    # mov [ecx*8+0002BC20h], dl: its SIB byte CD and the low byte of its
    # relocated address 20 read as int 20h (design record 0025, section 5).
    relocated = calls + b"\x88\x14\xcd\x20\xbc\x02\x00\xc3"
    at_address = b"\x07\x00\x12\x00\x01\x00\x10"          # 32-bit offset at 12h, object 1, offset 1000h
    as_list = b"\x27\x10\x02\x01\x00\x10\x00\x00\x30\x00\x12\x00"   # the same, second in a source list of two
    cases = [
        ("named and ordinal imports",
         lambda: imports(make_pe({"NTOSKRNL.exe": ["IoCreateDevice", 7]})),
         {("ntoskrnl.exe", "IoCreateDevice"), ("ntoskrnl.exe", "#7")}),
        ("a known PE ordinal matches the named row",
         lambda: compare(imports(make_pe({"COMCTL32.DLL": [17]})),
                         parse_list("comctl32.dll!InitCommonControls\r\n")), []),
        ("the named PE import matches the named row",
         lambda: compare(imports(make_pe({"comctl32.dll": ["InitCommonControls"]})),
                         parse_list("comctl32.dll!InitCommonControls\r\n")), []),
        ("both PE forms count once and match the named row",
         lambda: compare(imports(make_pe({"comctl32.dll": [17, "InitCommonControls"]})),
                         parse_list("comctl32.dll!InitCommonControls\r\n")), []),
        ("an unknown PE ordinal is still unlisted",
         lambda: compare(imports(make_pe({"comctl32.dll": [18]})), set()),
         ["imports comctl32.dll!#18, which its list does not hold"]),
        ("a known ordinal in another PE module is still unlisted",
         lambda: compare(imports(make_pe({"kernel32.dll": [17]})), set()),
         ["imports kernel32.dll!#17, which its list does not hold"]),
        ("a known delay ordinal and a regular name count once",
         lambda: imports(make_pe({"comctl32.dll": ["InitCommonControls"]},
                                 delay={"comctl32.dll": [17]})),
         {("comctl32.dll", "InitCommonControls")}),
        ("PE aliases do not apply to NE imports",
         lambda: imports(make_ne([(1, 1, 17)], modules=("COMCTL32.DLL",))),
         {("comctl32.dll", "#17")}),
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
        ("an NE image: an imported ordinal and an imported name",
         lambda: imports(make_ne([(1, 1, 5), (2, 2, "MessageBox"), (1, 1, 5)])),
         {("kernel", "#5"), ("user", "MessageBox")}),
        ("an NE module reference out of range fails",
         lambda: outcome(lambda: imports(make_ne([(1, 3, 5)]))), "fault"),
        ("an NE image whose relocations are cut off fails",
         lambda: outcome(lambda: imports(make_ne([(1, 1, 5)])[:0x212])), "fault"),
        ("an LE image: a VxDCall and a VxDJmp",
         lambda: imports(make_le(calls)), {("vxd-0001", "000e"), ("vxd-0001", "0146")}),
        ("an LE Hook_Device_Service call also names the service being hooked",
         lambda: imports(make_le(bytes.fromhex("b8 0e 00 33 00 be 00 01 00 00 cd 20 90 00 01 00")),
                         hook_targets=True),
         {("vxd-0001", "0090"), ("vxd-0033", "000e")}),
        ("an LE image: an int 20h whose bytes a fixup writes is no call",
         lambda: imports(make_le(relocated, fixups=at_address)), two),
        ("the same bytes with no fixup there are read as a call",
         lambda: imports(make_le(relocated)), two | {("vxd-c300", "02bc")}),
        ("an int 20h that is the displacement of a near call into the object is no call",
         lambda: imports(make_le(bytes(0xE000) + calls + bytes((0xE8, 0xCD, 0x20, 0xFF, 0xFF, 0x39, 0x5D)) + bytes(0x100), psize=0x10000, pad=0x10000)), two),
        ("a forward near call whose displacement reads CD 20 and that another call matches is no call",
         lambda: imports(forward(0xE8, 0x0001, True)), two),
        ("the same with a jump (E9) is no call",
         lambda: imports(forward(0xE9, 0x0001, True)), two),
        ("the same with displacement 0x7F20CD is no call",
         lambda: imports(forward(0xE8, 0x007F, True)), two),
        ("the same with displacement 0x8020CD is read as a call",
         lambda: imports(forward(0xE8, 0x0080, True)), two | {("vxd-4489", "0080")}),
        ("the same under 64 KB (service word 0) is read as a call",
         lambda: imports(forward(0xE8, 0x0000, True)), two | {("vxd-4489", "0000")}),
        ("the same under 64 KB, whose target the map names and whose E8 starts an instruction, is no call",
         lambda: imports(forward(0xE8, 0x0000, True), symbols={1: {0, 20 + 0x20CD}}), two),
        ("the same under 64 KB with a map not naming the target is read as a call",
         lambda: imports(forward(0xE8, 0x0000, True), symbols={1: {0}}), two | {("vxd-4489", "0000")}),
        ("the same under 64 KB no other call matches is read as a call, though the map names its target",
         lambda: imports(forward(0xE8, 0x0000, False), symbols={1: {0, 20 + 0x20CD}}), two | {("vxd-4489", "0000")}),
        ("a forward branch no other call matches is read as a call",
         lambda: imports(forward(0xE8, 0x0001, False)), two | {("vxd-4489", "0001")}),
        ("a backward near call past 64 KB whose displacement reads CD 20, that another call matches and whose target the map names is no call",
         lambda: imports(backward(0xE8, 0xFFFE, True)[0], symbols=backward(0xE8, 0xFFFE, True)[1]), two),
        ("the same with a jump (E9) is no call",
         lambda: imports(backward(0xE9, 0xFFFE, True)[0], symbols=backward(0xE9, 0xFFFE, True)[1]), two),
        ("the same with no map is read as a call",
         lambda: imports(backward(0xE8, 0xFFFE, True, mapped=False)[0]), two | {("vxd-4489", "7ffe")}),
        ("the same with a map not naming the target is read as a call",
         lambda: imports(backward(0xE8, 0xFFFE, True)[0], symbols=map_symbols("0001:00000000  _Start\n")),
         two | {("vxd-4489", "7ffe")}),
        ("a backward branch past 64 KB no other call matches is read as a call, though the map names its target",
         lambda: imports(backward(0xE8, 0xFFFE, False)[0], symbols=backward(0xE8, 0xFFFE, False)[1]),
         two | {("vxd-4489", "7ffe")}),
        ("the same where the E8 is the immediate of an instruction before it is read as a call",
         lambda: imports(*cng_backward(bytes((0x90, 0xB0)))), two | {("vxd-4489", "7ffe")}),
        ("a VxDJmp after a VxD call and mov al, E8h is read as one: the call's dword is no instructions",
         lambda: imports(*cng_backward(bytes.fromhex("90 cd 20 25 00 01 00 b0"))),
         two | {("vxd-0001", "0025"), ("vxd-4489", "7ffe")}),
        ("a backward near call right after a VxD call is a branch, not a VxD call",
         lambda: imports(*cng_backward(bytes.fromhex("cd 20 4f 00 01 00"))), two | {("vxd-0001", "004f")}),
        ("the decoder reads int 20h with its dword as six bytes, another int as two",
         lambda: [x86_length(bytes.fromhex(h), 0) for h in ("cd 20 01 00 01 00", "cd 21", "cd 20 01")], [6, 2, None]),
        ("the decoder: lengths of a ModRM with SIB and disp32, a 66 immediate, F6 /0 and /2, enter, a 0F jcc",
         lambda: [x86_length(bytes.fromhex(h), 0) for h in ("8b 84 24 00 01 00 00", "66 b8 34 12", "f6 05 00 00 00 00 01",
                                                           "f6 d0", "c8 10 00 00", "0f 84 00 00 00 00", "0f 0b", "0f 04")],
         [7, 4, 7, 2, 4, 6, 2, None]),
        ("a map's memory map lines are read by object, the rest not",
         lambda: map_symbols("Segment  Class\n0001:00000010  _A\n0001:00000020* _B\n0002:00000030+ _C\n.text  CODE  AUTO  0001:0003c930   000041e8\n"),
         {1: {0x10, 0x20}, 2: {0x30}}),
        ("an int 20h after the end of an immediate (8B 45 E8) with no other call is read as a call",
         lambda: imports(make_le(calls + bytes((0x8B, 0x45, 0xE8, 0xCD, 0x20, 0x01, 0x00, 0x89, 0x44, 0x24, 0x10)) + bytes(0x12100), psize=0x20000, pad=0x20000)),
         two | {("vxd-4489", "0001")}),
        ("a VxDCall to an unlisted device after an immediate ending in E8, no other call to its target, is reported",
         lambda: imports(make_le(calls + bytes((0xB8, 0, 0, 0, 0xE8, 0xCD, 0x20, 0x01, 0x00, 0xEF, 0xBE)) + bytes(0x12100), psize=0x20000, pad=0x20000)),
         two | {("vxd-beef", "0001")}),
        ("a real VxDCall right after a call is read as a call",
         lambda: imports(make_le(calls + bytes((0xE8, 0x10, 0x00, 0x00, 0x00, 0xCD, 0x20, 0x01, 0x00, 0x01, 0x00)) + bytes(0x100))),
         two | {("vxd-0001", "0001")}),
        ("an int 20h after an E8 byte that is the end of an immediate and whose service is 0 is read as a call",
         lambda: imports(make_le(bytes((0xB8, 0, 0, 0, 0xE8, 0xCD, 0x20, 0, 0, 0xEF, 0xBE)) + bytes(0x2100), psize=0x4000, pad=0x4000)),
         {("vxd-beef", "0000")}),
        ("a fixup in a source list is read",
         lambda: imports(make_le(relocated, fixups=as_list)), two),
        ("an LE fixup to an imported module fails",
         lambda: outcome(lambda: imports(make_le(relocated, fixups=b"\x07\x01\x12\x00\x01\x05\x00"))), "fault"),
        ("an LE additive fixup fails",
         lambda: outcome(lambda: imports(make_le(relocated, fixups=b"\x07\x04\x12\x00\x01\x00\x10\x00\x00"))), "fault"),
        ("an LE fixup with a flag this check does not read fails",
         lambda: outcome(lambda: imports(make_le(relocated, fixups=b"\x07\x08\x12\x00\x01\x00\x10"))), "fault"),
        ("an LE fixup with a reserved source bit fails",
         lambda: outcome(lambda: imports(make_le(relocated, fixups=b"\x47\x00\x12\x00\x01\x00\x10"))), "fault"),
        ("an LE fixup of an unknown source type fails",
         lambda: outcome(lambda: imports(make_le(relocated, fixups=b"\x04\x00\x12\x00\x01\x00\x10"))), "fault"),
        ("an LE fixup record cut off fails",
         lambda: outcome(lambda: imports(make_le(relocated, fixups=at_address[:5]))), "fault"),
        ("LE fixups past the end of the file fail",
         lambda: outcome(lambda: imports(make_le(relocated, fixups=at_address, fixup_end=0x10000))), "fault"),
        ("an LE image: a data object is not read",
         lambda: imports(make_le(calls, executable=False)), set()),
        ("an LE image that imports modules fails",
         lambda: outcome(lambda: imports(make_le(calls, imported=1))), "fault"),
        ("an LE page numbered 0 fails",
         lambda: outcome(lambda: imports(make_le(calls, entry=(0, 0, 0, 0)))), "fault"),
        ("an LE page of another type fails",
         lambda: outcome(lambda: imports(make_le(calls, entry=(0, 0, 1, 1)))), "fault"),
        ("an NE segment table cut off fails",
         lambda: outcome(lambda: imports(ne_moved("seg", 6))), "fault"),
        ("the same image with the whole entry is read",
         lambda: imports(ne_moved("seg", 8)), set()),
        ("an NE module reference table cut off fails, though no relocation uses it",
         lambda: outcome(lambda: imports(ne_moved("mod", 1))), "fault"),
        ("an LE page size of 0 fails",
         lambda: outcome(lambda: imports(make_le(calls, psize=0))), "fault"),
        ("an LE last page larger than a page fails",
         lambda: outcome(lambda: imports(make_le(calls, last=0x1001, pad=0x1001))), "fault"),
        ("an LE page numbered past the file's pages fails",
         lambda: outcome(lambda: imports(make_le(calls, entry=(0, 0, 2, 0), pad=0x2000))), "fault"),
        ("an LX image fails", lambda: outcome(lambda: imports(bytes(lx))), "fault"),
        ("an ARM image fails", lambda: outcome(lambda: imports(make_pe(machine=0x1C0))), "fault"),
        ("an amd64 image with a PE32 optional header fails",
         lambda: outcome(lambda: imports(make_pe(machine=0x8664)[:0x58] + b"\x0b\x01" +
                                          make_pe(machine=0x8664)[0x5a:])), "fault"),
        ("a PE32+ image reads its 8-byte thunks, names and ordinals",
         lambda: imports(make_pe({"NTOSKRNL.exe": ["IoCreateDevice", 7]}, machine=0x8664)),
         {("ntoskrnl.exe", "IoCreateDevice"), ("ntoskrnl.exe", "#7")}),
        ("a PE32+ image reads its delay imports",
         lambda: imports(make_pe({"a.dll": ["F"]}, delay={"B.DLL": ["G"]}, machine=0x8664)),
         {("a.dll", "F"), ("b.dll", "G")}),
        ("a PE32+ image's data directory count is checked",
         lambda: outcome(lambda: imports(make_pe({"a.dll": ["F"]}, dirs=17, machine=0x8664))), "fault"),
        ("a PE32 image is still read as x86",
         lambda: imports(make_pe({"a.dll": ["F"]})), {("a.dll", "F")}),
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
        ("a VxD service row", lambda: parse_list("vxd-0001!000e  Schedule_Global_Event\r\n"),
         {("vxd-0001", "000e")}),
        ("a VxD service row in upper case fails", lambda: outcome(lambda: parse_list("vxd-0001!000E\r\n")), "fault"),
        ("a match", lambda: compare({("a.dll", "F")}, {("a.dll", "F")}), []),
        ("an import not listed", lambda: len(compare({("a.dll", "F"), ("a.dll", "G")}, {("a.dll", "F")})), 1),
        ("a row not imported", lambda: len(compare({("a.dll", "F")}, {("a.dll", "F"), ("a.dll", "G")})), 1),
        ("the name is held to its case",
         lambda: len(compare(imports(make_pe({"A.DLL": ["f"]})), parse_list("a.dll!F\r\n"))), 2),
        ("the module is matched without case",
         lambda: compare(imports(make_pe({"A.DLL": ["F"]})), parse_list("a.Dll!F\r\n")), []),
        ("NT3 plain wizard has one list",
         lambda: list_names("build/NT3/SETUP.EXE"), ("nt3-setup.exe.allow",)),
        ("FAIL uses its own wizard list",
         lambda: list_names("build/FAIL/SETUP.EXE"), ("fail-setup.exe.allow", "setup.exe.allow")),
        ("an ordinary Setup tries its folder list before the generic list",
         lambda: list_names("build/other/SETUP.EXE"), ("other-setup.exe.allow", "setup.exe.allow")),
        ("an ordinary Setup uses its folder list when present",
         lambda: list_for("build/WIN3/SETUP.EXE", LISTS),
         os.path.join(LISTS, "win3-setup.exe.allow")),
        ("an ordinary Setup uses the generic list when the folder list is absent",
         lambda: list_for("build/other/SETUP.EXE", LISTS),
         os.path.join(LISTS, "setup.exe.allow")),
        *[(f"{level} Setup uses the desktop import list",
           lambda level=level: list_for(f"build/setup/{level}/SETUP.EXE", LISTS),
           os.path.join(LISTS, "desktop-setup.exe.allow"))
          for level in ("95", "98-me", "nt4", "nt-x86", "nt-x64")],
        ("the USBD detector uses the detect folder list",
         lambda: list_names("build/detect/WKDUSBP.SYS"),
         ("detect-wkdusbp.sys.allow", "wkdusbp.sys.allow")),
        ("helper rollback host uses the ordinary host list",
         lambda: list_names("build/WDMHOSTF.SYS"), ("wdmhost.sys.allow",)),
    ]
    rows = {("usbd.sys", "F")}
    both = lambda system, filename: {"F"} if filename == "usbd.exp" else None
    cases += [
        ("systems row in every catalog", lambda: check_systems(rows, ["a", "b"], both), None),
        ("systems row missing from one catalog", lambda: outcome(lambda: check_systems(rows, ["a", "b"], lambda s, f: {"F"} if s == "a" else set())), "fault"),
        ("systems missing module catalog", lambda: outcome(lambda: check_systems({("other.sys", "F")}, ["a"], both)), "fault"),
        ("systems missing known module catalog", lambda: outcome(lambda: check_systems(rows, ["a"], lambda s, f: None)), "fault"),
        ("systems ntkern serves both modules", lambda: check_systems({("ntoskrnl.exe", "F"), ("hal.dll", "F")}, ["me"], lambda s, f: {"F"} if f == "ntkern.exp" else None), None),
        ("systems qualified catalog takes precedence", lambda: outcome(lambda: check_systems({("hal.dll", "F")}, ["me"], lambda s, f: set() if f == "hal.exp" else {"F"})), "fault"),
        ("systems parsed", lambda: list_systems("# systems: w2k-rtm w2k-sp4"), ["w2k-rtm", "w2k-sp4"]),
        ("systems whitespace parsed", lambda: list_systems("  # systems: me  "), ["me"]),
        ("systems malformed fails", lambda: outcome(lambda: list_systems("# systems me")), "fault"),
        ("systems malformed variant 0", lambda: outcome(lambda: list_systems('# Systems: me')), "fault"),
        ("systems malformed variant 1", lambda: outcome(lambda: list_systems('#systems: me')), "fault"),
        ("systems malformed variant 2", lambda: outcome(lambda: list_systems('#\tsystems: me')), "fault"),
        ("systems malformed variant 3", lambda: outcome(lambda: list_systems('#  systems: me')), "fault"),
        ("systems malformed variant 4", lambda: outcome(lambda: list_systems('# SYSTEMS me')), "fault"),
        ("systems missing separator space fails", lambda: outcome(lambda: list_systems("# systems:me")), "fault"),
        ("systems empty fails", lambda: outcome(lambda: list_systems("# systems:")), "fault"),
        ("systems path fails", lambda: outcome(lambda: list_systems("# systems: ../other")), "fault"),
        ("systems repeated fails", lambda: outcome(lambda: list_systems("# systems: me me")), "fault"),
        ("own module passes the catalogs", lambda: check_systems({("own.sys", "F"), ("usbd.sys", "F")}, ["a"], both, ["own.sys"]), None),
        ("own module does not excuse another", lambda: outcome(lambda: check_systems({("other.sys", "F")}, ["a"], both, ["own.sys"])), "fault"),
        ("own parsed", lambda: list_own("# own: wkw120.sys"), ["wkw120.sys"]),
        ("own absent", lambda: list_own("# systems: me"), []),
        ("own malformed fails", lambda: outcome(lambda: list_own("#own: a.sys")), "fault"),
        ("own not a driver fails", lambda: outcome(lambda: list_own("# own: ntoskrnl.exe")), "fault"),
        ("own repeated fails", lambda: outcome(lambda: list_own("# own: a.sys a.sys")), "fault"),
        ("own line repeated fails", lambda: outcome(lambda: list_own("# own: a.sys\n# own: b.sys")), "fault"),
    ]
    # Hosted rows (design record 0101, section 5): a route listing serves
    # system "old", whose catalog lacks G; "new" has G natively.
    krows = {("ntoskrnl.exe", "F"), ("ntoskrnl.exe", "G")}
    kcat = lambda s, f: ({"F", "G"} if s == "new" else {"F"}) if f == "ntoskrnl.exp" else None
    route_ok = lambda r: (frozenset(["old"]), {("ntoskrnl.exe", "G")}) if r == "host" else None
    route_lacks = lambda r: (frozenset(["old"]), {("ntoskrnl.exe", "F")}) if r == "host" else None
    route_elsewhere = lambda r: (frozenset(["other"]), {("ntoskrnl.exe", "G")}) if r == "host" else None
    hg = {("ntoskrnl.exe", "G"): ("host",)}
    cases += [
        ("hosted parsed", lambda: list_hosted("ntoskrnl.exe!G  hosted: host,vmm  why\r\nntoskrnl.exe!F\r\n"),
         {("ntoskrnl.exe", "G"): ("host", "vmm")}),
        ("hosted after DATA parsed", lambda: list_hosted("ntoskrnl.exe!S DATA a cell; hosted: vmm\r\n"),
         {("ntoskrnl.exe", "S"): ("vmm",)}),
        ("hosted without route fails", lambda: outcome(lambda: list_hosted("ntoskrnl.exe!G hosted:\r\n")), "fault"),
        ("hosted without space fails", lambda: outcome(lambda: list_hosted("ntoskrnl.exe!G hosted:host\r\n")), "fault"),
        ("hosted capitalised fails", lambda: outcome(lambda: list_hosted("ntoskrnl.exe!G Hosted: host\r\n")), "fault"),
        ("hosted twice fails", lambda: outcome(lambda: list_hosted("ntoskrnl.exe!G hosted: a hosted: b\r\n")), "fault"),
        ("hosted repeated route fails", lambda: outcome(lambda: list_hosted("ntoskrnl.exe!G hosted: a,a\r\n")), "fault"),
        ("hosted empty route fails", lambda: outcome(lambda: list_hosted("ntoskrnl.exe!G hosted: a,\r\n")), "fault"),
        ("a word ending in hosted is no note", lambda: list_hosted("ntoskrnl.exe!G unhosted: here\r\n"), {}),
        ("a hyphenated hosted is no note", lambda: list_hosted("ntoskrnl.exe!G not-hosted: here\r\n"), {}),
        ("a hyphenated hosted beside a note is not read",
         lambda: list_hosted("ntoskrnl.exe!G hosted: a not-hosted: b\r\n"), {("ntoskrnl.exe", "G"): ("a",)}),
        ("route listing comment on serving parsed",
         lambda: parse_route("# serves: a\r\n# serves as the host\r\nx.sys!G\r\n", "t"),
         (frozenset(["a"]), {("x.sys", "G")})),
        ("hosted ordinal fails", lambda: outcome(lambda: list_hosted("ntoskrnl.exe!#5 hosted: a\r\n")), "fault"),
        ("a hosted row passes where its route serves", lambda: check_systems(krows, ["old", "new"], kcat, (), hg, route_ok), None),
        ("a hosted row fails where its route lacks it",
         lambda: outcome(lambda: check_systems(krows, ["old"], kcat, (), hg, route_lacks)), "fault"),
        ("a hosted row stays held to the catalog where no route serves",
         lambda: outcome(lambda: check_systems(krows, ["old"], kcat, (), hg, route_elsewhere)), "fault"),
        ("a row without the note stays held to the catalog",
         lambda: outcome(lambda: check_systems(krows, ["old"], kcat, (), {}, route_ok)), "fault"),
        ("a hosted row names a route with no listing",
         lambda: outcome(lambda: check_systems(krows, ["new"], kcat, (), {("ntoskrnl.exe", "G"): ("none",)}, route_ok)), "fault"),
        ("every serving route must hold a hosted row",
         lambda: outcome(lambda: check_systems(krows, ["old"], kcat, (), {("ntoskrnl.exe", "G"): ("host", "two")},
                                               lambda r: route_ok(r) if r == "host" else route_lacks("host"))), "fault"),
        ("a hosted note on an own module fails",
         lambda: outcome(lambda: check_systems({("own.sys", "F")}, ["old"], kcat, ["own.sys"],
                                               {("own.sys", "F"): ("host",)}, route_ok)), "fault"),
        ("route listing parsed", lambda: parse_route("# serves: nt31 nt4\r\nNTOSKRNL.EXE!G\r\n", "t"),
         (frozenset(["nt31", "nt4"]), {("ntoskrnl.exe", "G")})),
        ("route listing without serves fails", lambda: outcome(lambda: parse_route("a.sys!G\r\n", "t")), "fault"),
        ("route listing serves repeated fails",
         lambda: outcome(lambda: parse_route("# serves: a\r\n# serves: b\r\n", "t")), "fault"),
        ("route listing row repeated fails",
         lambda: outcome(lambda: parse_route("# serves: a\r\nx.sys!G\r\nX.SYS!G\r\n", "t")), "fault"),
        ("route listing row with notes fails",
         lambda: outcome(lambda: parse_route("# serves: a\r\nx.sys!G note\r\n", "t")), "fault"),
    ]
    def bad_ordinal64():
        data = bytearray(make_pe({"a.dll": [5]}, machine=0x8664))
        image = Image(data)
        desc = next(image.descriptors(1, 20))
        lookup = struct.unpack_from("<I", data, desc)[0]
        # a bit above the ordinal in the one thunk of the one descriptor
        struct.pack_into("<Q", data, image.offset(lookup, 8), (1 << 63) | (1 << 20) | 5)
        return bytes(data)

    def data_case(name, note, branch=False, systems=(), list_name="fixture.sys.allow", make64=False):
        data = (make_data_pe64 if make64 else make_data_pe)(name, branch)
        declared = set()
        parse_list("ntoskrnl.exe!" + name + note, declared)
        check_data_imports(data, imports(data), declared, systems, list_name)

    cases += [
        ("an object type row requires DATA on 98",
         lambda: outcome(lambda: data_case("ExEventObjectType", "", systems=["w98fe"])), "fault"),
        ("an object type row requires DATA without a catalog",
         lambda: outcome(lambda: data_case("OtherObjectType", " ordinary note")), "fault"),
        ("a process type row requires DATA",
         lambda: outcome(lambda: data_case("PsProcessType", "")), "fault"),
        ("a thread type row requires DATA",
         lambda: outcome(lambda: data_case("PsThreadType", "")), "fault"),
        ("a DATA row requires a reason",
         lambda: outcome(lambda: data_case("IoFileObjectType", " DATA")), "fault"),
        ("a declared data load uses the IAT",
         lambda: data_case("IoFileObjectType", " DATA For file handles"), None),
        ("an altered data load jumps through the IAT",
         lambda: outcome(lambda: data_case("IoFileObjectType", " DATA For file handles", True)), "fault"),
        ("a PE32+ data load uses the IAT",
         lambda: data_case("IoFileObjectType", " DATA For file handles", False, make64=True), None),
        ("an altered PE32+ data load jumps through the IAT",
         lambda: outcome(lambda: data_case("IoFileObjectType", " DATA For file handles", True, make64=True)), "fault"),
        ("a PE32+ ordinal thunk with bits above the ordinal fails",
         lambda: outcome(lambda: imports(bad_ordinal64())), "fault"),
        ("an amd64 image prefers its architecture list",
         lambda: list_names("build/b64/WKW69T.SYS", True),
         ("x64-wkw69t.sys.allow", "wkw69t.sys.amd64.allow", "b64-wkw69t.sys.allow", "wkw69t.sys.allow")),
        ("the amd64 KMDF framework requires an architecture list",
         lambda: list_names("build/amd64/WDF01000.SYS", True),
         ("x64-wdf01000.sys.allow", "wdf01000.sys.amd64.allow")),
        ("the x86 KMDF framework uses its original list",
         lambda: list_names("build/x86/WDF01000.SYS"),
         ("x86-wdf01000.sys.allow", "wdf01000.sys.allow")),
        ("a legacy list keeps its existing scope",
         lambda: data_case("IoFileObjectType", "", list_name="win95-ks.sys.allow"), None),
        ("a non-98 catalog keeps its existing scope",
         lambda: data_case("IoFileObjectType", "", systems=["w2k-rtm"]), None),
        ("a 98-family catalog enables the rule on any list",
         lambda: outcome(lambda: data_case("IoFileObjectType", "", systems=["me"],
                                           list_name="win95-ks.sys.allow")), "fault"),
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
    if "--nt3-variant" in args:
        at = args.index("--nt3-variant")
        if at + 1 >= len(args) or args[at + 1] != "plain":
            print("check-imports: --nt3-variant needs plain")
            return 1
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
                data = handle.read()
            symbols = None
            mapped = os.path.splitext(path)[0] + ".map"
            if os.path.isfile(mapped):
                with open(mapped, "r", encoding="latin-1") as handle:
                    symbols = map_symbols(handle.read())
            found = imports(data, hook_targets=os.path.basename(path).lower() == "wkw120.vxd", symbols=symbols)
            head, signature = new_header(data)
            wide = signature == b"PE" and u16(data, head + 4) == 0x8664
        except (OSError, IOError, Fault) as error:
            print("FAIL {}: {}".format(path, error))
            failed += 1
            continue
        if report:
            print("# " + path)
            for module, name in sorted(found, key=lambda k: (k[0], k[1] or "")):
                print("{}!{}".format(module, name))
            continue
        listed = list_for(path, lists, wide)
        if listed is None:
            print("FAIL {}: no list in {}".format(path, lists))
            failed += 1
            continue
        try:
            with open(listed, "rb") as handle:
                listing = handle.read().decode("ascii")
                declared = set()
                allowed = parse_list(listing, declared)
                systems = list_systems(listing)
                check_data_imports(data, found, declared, systems, os.path.basename(listed))
                check_systems(allowed, systems, disk_catalog(lists), list_own(listing),
                              list_hosted(listing), disk_routes(lists))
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
