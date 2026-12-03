"""The names a Windows 9x VxD registers for WDM drivers, and the WDM 1.0 surface.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

On Windows 98 a WDM driver's imports of NTOSKRNL.EXE and HAL.DLL are not
resolved against a PE file of that name: VxDs register export tables with
VXDLDR's PE loader, by the service _PELDR_AddExportTable (VXDLDR, device 27h,
service 0Ch; the Windows 98 DDK's vxdldr.h gives its nine arguments: the
table's handle, the module's name, the counts of functions and of names, the
ordinal base, the name, ordinal and address arrays, and a list). This reads,
from a VxD file (LE) or from each module of a W3 container (VMM32.VXD), every
call of that service whose nine arguments are pushed as immediates, and the
names of the table each call registers. Nothing is run; the file's own
fixups give the pointers.

Usage, from src/:
  python3 qa/vxd_export_tables.py tables VXD [VXD ...]
  python3 qa/vxd_export_tables.py ndis-summary VXD [VXD ...]
  python3 qa/vxd_export_tables.py floor WDM.LIB WDM.H OUT.csv VXD [VXD ...]
  python3 qa/vxd_export_tables.py cover SURFACE.csv EXPORTS OUT.csv
  python3 qa/vxd_export_tables.py selftest

tables prints each call: the file (and W3 module), the module it registers
under, the number of names, and the names. floor writes the WDM 1.0 surface
of design record 0022: one row for each NTOSKRNL.EXE or HAL.DLL name that the
kit's wdm.lib imports or that the VxDs register, with whether the kit's
wdm.h spells it and which file registers it. cover reads that CSV's floor
(the rows both in the kit's wdm.lib and registered) and writes, for each
name, whether WINWDM.386's second stage supplies it and where WDMHOST.SYS
finds it on NT 3.1, 3.5, 3.51 and 4.0 ("system", "host" or nothing), by
host_resolve.py's order; EXPORTS is the folder host_resolve.py --exports
takes. A name is measured, not its behaviour (design record 0022, section 4).
ndis-summary prints the count, highest named ordinal, next layer base and
FNV-1a hash for each standalone NDIS.VXD.
"""
import csv
import hashlib
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import wdm_level_surface  # noqa: E402  (the reader of wdm.lib)
import host_resolve  # noqa: E402  (the driver host's resolution)

ADD_EXPORT_TABLE = b"\xcd\x20\x0c\x00\x27\x00"   # int 20h, dd 0027000Ch
MODULES = ("NTOSKRNL.EXE", "HAL.DLL")


def le_modules(data):
    """(name, offset of the LE header) of a VxD, or of each module of a W3 container."""
    off, = struct.unpack_from("<I", data, 0x3C)
    sig = data[off:off + 2]
    if sig == b"LE":
        return [(None, off)]
    if sig != b"W3":
        raise ValueError("neither LE nor W3 at %#x" % off)
    count, = struct.unpack_from("<H", data, off + 4)
    result = []
    for i in range(count):
        ent = off + 16 + 16 * i
        result.append((data[ent:ent + 8].rstrip(b" \0").decode("ascii"),
                       struct.unpack_from("<I", data, ent + 8)[0]))
    return result


class LE:
    """An LE module's objects, loaded with their internal 32-bit fixups applied.

    Object k is placed at k * BASE, so that a pointer names its object. An
    object page table entry holds a page number (three bytes, high first)
    that is both the data page and the page's entry in the fixup page table;
    VMM32.VXD's modules show that the two follow it, not the logical order."""
    BASE = 0x1000000

    def __init__(self, data, le):
        def h(o):
            return struct.unpack_from("<I", data, le + o)[0]
        npages, psize, objtab, nobj, pagetab = h(0x14), h(0x28), h(0x40), h(0x44), h(0x48)
        fpt, frt, datapages = h(0x68), h(0x6C), h(0x80)
        number = {}
        for i in range(1, npages + 1):
            e = data[le + pagetab + 4 * (i - 1):le + pagetab + 4 * i]
            number[i] = (e[0] << 16) | (e[1] << 8) | e[2]
        self.objects = {}
        self.code_sizes = {}
        self.fixups = set()
        for k in range(1, nobj + 1):
            vsize, _base, flags, first, count, _ = struct.unpack_from("<6I", data, le + objtab + 24 * (k - 1))
            buf = bytearray(max(vsize, count * psize))
            for p in range(count):
                at = datapages + (number[first + p] - 1) * psize
                chunk = data[at:at + psize]
                buf[p * psize:p * psize + len(chunk)] = chunk
            self.objects[k] = buf
            if flags & 4:
                self.code_sizes[k] = vsize
            for p in range(count):
                page = number[first + p]
                start, end = struct.unpack_from("<II", data, le + fpt + 4 * (page - 1))
                self._fixups(data, le + frt + start, le + frt + end, k, buf, p * psize)

    def _fixups(self, data, pos, stop, k, buf, pagebase):
        while pos < stop:
            src, flags = data[pos], data[pos + 1]
            pos += 2
            if src & 0x20:
                n = data[pos]
                pos += 1
            else:
                single, = struct.unpack_from("<h", data, pos)
                pos += 2
            if flags & 3:
                raise ValueError("an import fixup; this reader reads internal references only")
            if flags & 0x40:
                tobj, = struct.unpack_from("<H", data, pos)
                pos += 2
            else:
                tobj = data[pos]
                pos += 1
            toff = 0
            if src & 0x0F != 2:
                if flags & 0x10:
                    toff, = struct.unpack_from("<I", data, pos)
                    pos += 4
                else:
                    toff, = struct.unpack_from("<H", data, pos)
                    pos += 2
            if src & 0x20:
                offs = struct.unpack_from("<%dh" % n, data, pos)
                pos += 2 * n
            else:
                offs = (single,)
            if src & 0x0F != 7:
                continue
            for so in offs:
                at = pagebase + so
                if 0 <= at <= len(buf) - 4:
                    struct.pack_into("<I", buf, at, (tobj * self.BASE + toff) & 0xFFFFFFFF)
                    self.fixups.add((k, at))

    def dword(self, va):
        return struct.unpack_from("<I", self.objects[va // self.BASE], va % self.BASE)[0]

    def cstr(self, va):
        buf = self.objects[va // self.BASE]
        o = va % self.BASE
        return bytes(buf[o:buf.index(b"\0", o)])

    def pointer(self, va):
        return (va // self.BASE, va % self.BASE) in self.fixups


# Push order of _PELDR_AddExportTable's arguments: list, addresses, ordinals,
# names, base, names count, functions count, module, handle. The five
# pointers are pushed with a fixup; the three numbers without one.
POINTERS = (1, 2, 3, 7, 8)
NUMBERS = (4, 5, 6)


def pushes(le, k, site):
    """The nine pushes before a call, in push order, or None: (value, is a pointer).

    Read backwards, a byte 68h or 6Ah may be an operand of the push before;
    so every way of reading nine pushes of the two forms (push imm32, push
    imm8 sign-extended) that ends at the call is tried, and the one whose
    pointers carry fixups and whose numbers do not is taken. None when no
    reading fits, or when two different ones do."""
    buf = le.objects[k]
    fits = []

    def walk(at, found):
        if len(found) == 9:
            args = found[::-1]
            if all(args[i][1] for i in POINTERS) and not any(args[i][1] for i in NUMBERS):
                fits.append(args)
            return
        if at >= 5 and buf[at - 5] == 0x68:
            walk(at - 5, found + [(struct.unpack_from("<I", buf, at - 4)[0], (k, at - 4) in le.fixups)])
        if at >= 2 and buf[at - 2] == 0x6A:
            walk(at - 2, found + [(struct.unpack_from("<b", buf, at - 1)[0] & 0xFFFFFFFF, False)])
    walk(site, [])
    if not fits or any(f != fits[0] for f in fits):
        return None
    return fits[0]


def tables(le):
    """[(module, [names])] of each call of _PELDR_AddExportTable read in an LE module."""
    out = []
    for k, buf in sorted(le.objects.items()):
        site = buf.find(ADD_EXPORT_TABLE)
        while site >= 0:
            args = pushes(le, k, site)
            # push order: list, addresses, ordinals, names, base, names count, functions count, module, handle
            if args:
                module = le.cstr(args[7][0]).decode("ascii")
                names = [le.cstr(le.dword(args[3][0] + 4 * i)).decode("ascii") for i in range(args[5][0])]
                out.append((module, names))
            else:
                out.append((None, None))
            site = buf.find(ADD_EXPORT_TABLE, site + 1)
    return out


def file_tables(path):
    """[(label, module, names)] of a VxD file."""
    data = open(path, "rb").read()
    base = os.path.basename(path).lower()
    out = []
    for name, off in le_modules(data):
        label = base + ("(%s)" % name if name else "")
        for module, names in tables(LE(data, off)):
            out.append((label, module, names))
    return out


def ndis_exports(le, code_sizes):
    """Sorted (name bytes, public ordinal, address) and base from code calls."""
    entries = {}
    layer_base = 0
    for k, size in sorted(code_sizes.items()):
        code = le.objects[k]
        site = code.find(ADD_EXPORT_TABLE, 0, size)
        while site >= 0:
            found = pushes(le, k, site)
            if found is None:
                raise ValueError("unreadable call in object %d at %#x" % (k, site))
            _, addresses, ordinals, names, base, named, functions, module, _ = (
                value for value, _ in found)
            if le.cstr(module).lower() == b"ndis.sys":
                if named > functions or base + functions > 0xFFFFFFFF:
                    raise ValueError("invalid table counts or ordinal base")
                layer_base = max(layer_base, base + functions)
                obj, offset = divmod(ordinals, LE.BASE)
                for i in range(named):
                    name = le.cstr(le.dword(names + 4 * i))
                    index, = struct.unpack_from("<H", le.objects[obj], offset + 2 * i)
                    if index >= functions or name in entries:
                        raise ValueError("invalid index or duplicate name")
                    entries[name] = base + index, le.dword(addresses + 4 * index)
            site = code.find(ADD_EXPORT_TABLE, site + 1, size)
    return sorted((name, *value) for name, value in entries.items()), layer_base


def ndis_hash(entries):
    """FNV-1a over sorted NUL-terminated names and little-endian DWORD ordinals."""
    value = 2166136261
    for name, ordinal, _ in entries:
        for byte in name + b"\0" + struct.pack("<I", ordinal):
            value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value


def ndis_summary(path):
    with open(path, "rb") as source:
        data = source.read()
    modules = le_modules(data)
    if len(modules) != 1 or modules[0][0] is not None:
        raise ValueError("expected standalone LE image")
    le = LE(data, modules[0][1])
    entries, layer_base = ndis_exports(le, le.code_sizes)
    if not entries:
        raise ValueError("no named NDIS exports")
    highest = max(entry[1] for entry in entries)
    print("%s sha256=%s count=%08x highest=%08x base=%08x hash=%08x" % (
        path, hashlib.sha256(data).hexdigest(), len(entries), highest, layer_base, ndis_hash(entries)))


def registered(paths):
    """{(MODULE, name): [labels]} of the NTOSKRNL.EXE and HAL.DLL names the files register."""
    found = {}
    for path in paths:
        for label, module, names in file_tables(path):
            if module and module.upper() in MODULES:
                for name in names:
                    found.setdefault((module.upper(), name), [])
                    if label not in found[(module.upper(), name)]:
                        found[(module.upper(), name)].append(label)
    return found


def floor(lib, header, out, paths):
    kit = wdm_level_surface.surface(lib)
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", open(header, "rb").read().decode("ascii", "replace"), flags=re.S)
    spelled = set(re.findall(r"[A-Za-z_]\w*", text))
    system = registered(paths)
    rows = sorted(set(kit) | set(system), key=lambda r: (r[1].lower(), r[0]))
    with open(out, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\r\n")
        w.writerow(["Module", "Name", "In the kit's wdm.lib", "Spelled in the kit's wdm.h", "Registered on 98 FE by"])
        for row in rows:
            w.writerow([row[0], row[1], "yes" if row in kit else "", "yes" if row[1] in spelled else "",
                        " ".join(system.get(row, []))])
    both = sum(1 for r in rows if r in kit and r in system)
    print("rows %d: kit %d, registered %d, both %d, kit only %d, registered only %d" % (
        len(rows), len(kit), len(system), both, len(kit) - both, len(system) - both))


def cover(surface, exports, out):
    with open(surface, newline="") as f:
        rows = [r for r in csv.reader(f)][1:]
    floor = [(r[0], r[1]) for r in rows if r[2] == "yes" and r[4]]
    vmm = wdm_level_surface.vmm_names()
    names = ["%s!%s" % (m.lower(), n) for m, n in floor]
    where = host_resolve.resolve(exports, names)
    with open(out, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\r\n")
        w.writerow(["Module", "Name", "WINWDM.386 stage 2"] + ["WDMHOST.SYS on " + s for s in host_resolve.SYSTEMS])
        for (m, n), full in zip(floor, names):
            w.writerow([m, n, "yes" if n in vmm else ""] + [where[s][full] or "" for s in host_resolve.SYSTEMS])
    print("floor %d: WINWDM.386 stage 2 %d; WDMHOST.SYS %s" % (len(floor), sum(1 for _, n in floor if n in vmm),
          ", ".join("%s %d (host %d)" % (s, sum(1 for x in names if where[s][x]),
                                          sum(1 for x in names if where[s][x] == "host")) for s in host_resolve.SYSTEMS)))


def selftest():
    # One object of one page: the call's pushes, the module name, two names, and the name array.
    page = bytearray(0x1000)
    strings = {0x200: b"ntoskrnl.exe\0", 0x210: b"IoFoo\0", 0x218: b"KeBar\0"}
    for at, s in strings.items():
        page[at:at + len(s)] = s
    array = 0x240
    pos, fix = 0x10, []

    def push_ptr(target):
        nonlocal pos
        page[pos] = 0x68
        struct.pack_into("<I", page, pos + 1, target)
        fix.append((pos + 1, target))
        pos += 5

    def push_imm(value):
        nonlocal pos
        page[pos:pos + 2] = bytes((0x6A, value))
        pos += 2
    push_imm(0)                          # list
    push_ptr(0x260)                      # addresses
    push_ptr(0x250)                      # ordinals
    push_ptr(array)                      # names
    push_imm(1)                          # ordinal base
    push_imm(2)                          # names
    push_imm(2)                          # functions
    push_ptr(0x200)                      # module
    push_ptr(0x270)                      # handle
    page[pos:pos + 6] = ADD_EXPORT_TABLE
    for i, at in enumerate((0x210, 0x218)):
        struct.pack_into("<I", page, array + 4 * i, at)
        fix.append((array + 4 * i, at))
    # The fixup records: type 7, internal, object 1, 16-bit target offset.
    records = b"".join(struct.pack("<BBhBH", 7, 0, so, 1, t) for so, t in fix)
    le = bytearray(0xC4)
    le[0:2] = b"LE"
    objtab, pagetab, fpt = 0xC4, 0xC4 + 24, 0xC4 + 28
    frt = fpt + 8
    datapages = 0x80 + frt + len(records)
    datapages = (datapages + 0xFF) & ~0xFF
    for off, val in ((0x14, 1), (0x28, 0x1000), (0x40, objtab), (0x44, 1), (0x48, pagetab),
                     (0x68, fpt), (0x6C, frt), (0x80, datapages)):
        struct.pack_into("<I", le, off, val)
    le += struct.pack("<6I", 0x1000, 0, 0x2045, 1, 1, 0)
    le += bytes((0, 0, 1, 0))
    le += struct.pack("<II", 0, len(records)) + records
    image = bytearray(0x80)
    image[0:2] = b"MZ"
    struct.pack_into("<I", image, 0x3C, 0x80)
    image += le
    image += b"\0" * (datapages - len(image)) + page
    found = tables(LE(bytes(image), 0x80))
    assert found == [("ntoskrnl.exe", ["IoFoo", "KeBar"])], found
    ndis = bytearray(image)
    ndis[datapages + 0x200:datapages + 0x20D] = b"NDIS.SYS\0\0\0\0\0"
    struct.pack_into("<HH", ndis, datapages + 0x250, 1, 0)
    struct.pack_into("<II", ndis, datapages + 0x260, LE.BASE + 0x30, LE.BASE + 0x40)
    le_ndis = LE(bytes(ndis), 0x80)
    entries, base = ndis_exports(le_ndis, le_ndis.code_sizes)
    assert entries == [(b"IoFoo", 2, LE.BASE + 0x40), (b"KeBar", 1, LE.BASE + 0x30)]
    assert base == 3 and ndis_hash(entries) == 0x9E71DF61
    # A push imm8 of -1 is sign-extended.
    other = bytearray(image)
    base = datapages + 0x10
    other[base + 21:base + 23] = bytes((0x6A, 0xFF))     # the functions count
    assert pushes(LE(bytes(other), 0x80), 1, pos)[6][0] == 0xFFFFFFFF
    # A pointer whose operand holds 68h before a push imm8: read backwards
    # from the push imm8, 68h is first taken as an opcode; the fixups decide.
    class Stub(object):
        pass
    stub = Stub()
    code = bytearray(bytes((0x6A, 0)))                    # list
    fix = set()
    for value in (0x260, 0x00680000, 0x240):              # addresses, ordinals (68h inside), names
        fix.add((1, len(code) + 1))
        code += bytes((0x68,)) + struct.pack("<I", value)
    code += bytes((0x6A, 1, 0x6A, 2, 0x6A, 2))            # base, names count, functions count
    for value in (0x200, 0x270):                          # module, handle
        fix.add((1, len(code) + 1))
        code += bytes((0x68,)) + struct.pack("<I", value)
    stub.objects, stub.fixups = {1: code}, fix
    got = pushes(stub, 1, len(code))
    assert got is not None and got[2] == (0x00680000, True) and got[4] == (1, False), got
    # A call whose arguments are not pushed as immediates is reported, unread.
    image[datapages + pos - 5] = 0x50
    assert tables(LE(bytes(image), 0x80)) == [(None, None)]
    print("vxd_export_tables selftest passed")


def main(argv):
    if argv[:1] == ["tables"] and len(argv) > 1:
        for path in argv[1:]:
            for label, module, names in file_tables(path):
                if names is None:
                    print("%s: a call not read (its arguments are not pushed immediates)" % label)
                else:
                    print("%s: %s %d: %s" % (label, module, len(names), " ".join(names)))
    elif argv[:1] == ["ndis-summary"] and len(argv) > 1:
        for path in argv[1:]:
            try:
                ndis_summary(path)
            except (OSError, ValueError, IndexError, KeyError, struct.error) as error:
                print("%s: %s" % (path, error), file=sys.stderr)
                return 1
    elif argv[:1] == ["floor"] and len(argv) > 4:
        floor(argv[1], argv[2], argv[3], argv[4:])
    elif argv[:1] == ["cover"] and len(argv) == 4:
        cover(argv[1], argv[2], argv[3])
    elif argv == ["selftest"]:
        selftest()
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
