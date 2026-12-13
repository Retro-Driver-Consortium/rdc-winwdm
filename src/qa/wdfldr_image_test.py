#!/usr/bin/env python3
"""Check a linked WDFLDR image: exports, entry point and imports.

    wdfldr_image_test.py selftest
    wdfldr_image_test.py x86|x86-wdk|amd64 <image>

Every image is read with the link map beside it (<image> with .map). The
nine exports (wdfldr.def) must resolve to the map's symbols and the entry
point must be the map's DriverEntry. An x86 image from the MSVC build has
its imports held by check-imports (wdfldr.sys.allow); the WDK's x86 check
image is held to the Windows 2000 catalogs (its imports differ from the
MSVC image's: ExFreePoolWithTag); the amd64 image is held to
wdfldr.sys.amd64.allow and to every catalog its "# systems:" line names
(scripts/imports/systems). An image named on the command line must exist;
only the selftest's pass over the build folder reports a missing image as
not built, not read.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import re
import struct

SRC = Path(__file__).resolve().parents[1]
IMPORTS = SRC.parent / 'scripts/imports'
ALLOW = IMPORTS / 'wdfldr.sys.amd64.allow'
X86_WDK_SYSTEMS = ('w2k-rtm', 'w2k-sp1', 'w2k-sp3', 'w2k-sp4')
CATALOG_FILES = {'ntoskrnl.exe': 'ntoskrnl.exp', 'hal.dll': 'hal.exp'}


class Image:
    def __init__(self, data, arch):
        self.data = data
        pe, = self.read('<I', 0x3c)
        if data[:2] != b'MZ' or data[pe:pe + 4] != b'PE\0\0':
            raise ValueError('missing PE signature')
        machine, count, _, _, _, opt_size, flags = self.read('<HHIIIHH', pe + 4)
        opt = pe + 24
        magic, = self.read('<H', opt)
        amd64 = arch == 'amd64'
        expected = (0x8664, 0x20b) if amd64 else (0x14c, 0x10b)
        if (machine, magic) != expected:
            raise ValueError('wrong machine or PE format for ' + arch)
        if flags & 0x2002 != 2 or self.read('<H', opt + 68)[0] != 1:
            raise ValueError('expected a native executable driver without the PE DLL bit')
        self.entry, = self.read('<I', opt + 16)
        self.base, = self.read('<Q' if amd64 else '<I', opt + (24 if amd64 else 28))
        directory = 112 if amd64 else 96
        self.thunk = '<Q' if amd64 else '<I'
        dirs, = self.read('<I', opt + directory - 4)
        if dirs < 2 or opt_size < directory + 16:
            raise ValueError('missing PE directories')
        self.export_dir, self.export_size, self.import_dir, self.import_size = self.read(
            '<IIII', opt + directory)
        if amd64 and dirs > 13:
            if opt_size < directory + 14 * 8:
                raise ValueError('truncated PE directories')
            if any(self.read('<II', opt + directory + 13 * 8)):
                raise ValueError('unexpected amd64 delay imports')
        self.sections = [
            self.read('<8sIIII', opt + opt_size + i * 40) for i in range(count)
        ]

    def read(self, fmt, offset):
        return struct.unpack_from(fmt, self.data, offset)

    def raw(self, rva, size):
        for _, _, base, raw_size, offset in self.sections:
            delta = rva - base
            if 0 <= delta and delta + size <= raw_size:
                return offset + delta
        raise ValueError('unmapped RVA %#x' % rva)

    def at(self, fmt, rva):
        return self.read(fmt, self.raw(rva, struct.calcsize(fmt)))

    def string(self, rva):
        offset = self.raw(rva, 1)
        end = self.data.index(b'\0', offset)
        self.raw(rva, end - offset + 1)
        return self.data[offset:end].decode('ascii')

    def in_text(self, rva):
        return any(name.rstrip(b'\0') == b'.text' and base <= rva < base + size
                   for name, size, base, _, _ in self.sections)

    def exports(self):
        count, names, addresses, pointers, ordinals = self.at('<IIIII', self.export_dir + 20)
        if count != 9 or names != 9:
            raise ValueError('expected nine named exports')
        exports = {}
        for i in range(names):
            pointer, = self.at('<I', pointers + i * 4)
            ordinal, = self.at('<H', ordinals + i * 2)
            if ordinal >= count:
                raise ValueError('bad export ordinal')
            rva, = self.at('<I', addresses + ordinal * 4)
            name = self.string(pointer)
            if (name in exports or not self.in_text(rva)
                    or self.export_dir <= rva < self.export_dir + self.export_size):
                raise ValueError('invalid export ' + name)
            exports[name] = rva
        if len(set(exports.values())) != count:
            raise ValueError('exports share an entry point')
        return exports

    def imports(self):
        imports = set()
        width = struct.calcsize(self.thunk)
        for offset in range(0, self.import_size - 19, 20):
            lookup, stamp, chain, name, iat = self.at('<IIIII', self.import_dir + offset)
            if not (lookup or stamp or chain or name or iat):
                return imports
            module = self.string(name).lower()
            thunk = lookup or iat
            while True:
                value, = self.at(self.thunk, thunk)
                if value == 0:
                    break
                if value > 0xffffffff or value & (1 << (width * 8 - 1)):
                    raise ValueError('non-name import from ' + module)
                imports.add(module + '!' + self.string(value + 2))
                thunk += width
        raise ValueError('unterminated import directory')


def export_symbols():
    definition = (SRC / 'kmdf/ldr/wdfldr.def').read_text(encoding='ascii')
    symbols = dict(re.findall(r'^\s+(\w+)=(\w+@\d+)$', definition, re.M))
    if len(symbols) != 9 or symbols.get('DllInitialize') != 'DllInitialize@4':
        raise ValueError('unexpected loader DEF')
    return symbols


def map_symbols(map_text):
    """The map's public symbols and their linked addresses."""
    return {name: int(address, 16) for name, address in re.findall(
        r'^\s+[0-9A-Fa-f]{4}:[0-9A-Fa-f]{8}\s+(\S+)\s+([0-9A-Fa-f]{8,16})\b', map_text, re.M)}


def map_name(arch, public, symbol):
    """amd64 names are undecorated; x86 (stdcall) carries _name@bytes."""
    return public if arch == 'amd64' else '_' + symbol


def check_exports(image, symbols, map_text, arch='x86'):
    exports = image.exports()
    if exports.keys() != symbols.keys():
        raise ValueError('exports differ from loader DEF')
    addresses = map_symbols(map_text)
    for name, symbol in symbols.items():
        wanted = map_name(arch, name, symbol)
        address = addresses.get(wanted)
        if address is None or address - image.base != exports[name]:
            raise ValueError('%s does not resolve to %s' % (name, wanted))


def check_entry(image, map_text, arch):
    wanted = map_name(arch, 'DriverEntry', 'DriverEntry@8')
    address = map_symbols(map_text).get(wanted)
    if address is None:
        raise ValueError('the map has no ' + wanted)
    if not image.in_text(image.entry) or image.entry != address - image.base:
        raise ValueError('entry point %#x is not %s at %#x' % (image.entry, wanted, address - image.base))


def allow_list(text):
    rows, systems = set(), []
    for line in text.splitlines():
        if line.startswith('# systems:'):
            if systems:
                raise ValueError('systems line repeated')
            systems = line[len('# systems:'):].split()
        row = line.split('#', 1)[0].strip()
        if row:
            rows.add(row)
    return rows, systems


def disk_catalog(system, filename):
    path = IMPORTS / 'systems' / system / filename
    if not path.is_file():
        return None
    return set(path.read_text(encoding='ascii').split())


def check_catalogs(imports, systems, catalog):
    if not systems:
        raise ValueError('no systems to hold the imports to')
    for system in systems:
        for row in sorted(imports):
            module, name = row.split('!', 1)
            filename = CATALOG_FILES.get(module)
            names = catalog(system, filename) if filename else None
            if names is None:
                raise ValueError('%s has no catalog for %s' % (system, module))
            if name not in names:
                raise ValueError('%s lacks %s' % (system, row))


def check_amd64_imports(imports, allow_text, catalog):
    allowed, systems = allow_list(allow_text)
    if not imports or imports != allowed:
        raise ValueError('amd64 imports differ from the list: extra %s, missing %s' % (
            ', '.join(sorted(imports - allowed)) or 'none', ', '.join(sorted(allowed - imports)) or 'none'))
    check_catalogs(imports, systems, catalog)
    return systems


def check(arch, path, explicit=True):
    if not path.is_file():
        if explicit:
            raise ValueError('%s: missing image' % path)
        print('%s: not built, not read' % path)
        return
    map_path = path.with_suffix('.map')
    if not map_path.is_file():
        raise ValueError('%s: missing link map' % map_path)
    map_text = map_path.read_text(encoding='ascii')
    image = Image(path.read_bytes(), 'amd64' if arch == 'amd64' else 'x86')
    check_entry(image, map_text, 'amd64' if arch == 'amd64' else 'x86')
    check_exports(image, export_symbols(), map_text, 'amd64' if arch == 'amd64' else 'x86')
    if arch == 'x86':
        print('%s: DriverEntry and nine export RVAs match the MSVC map' % path)
    elif arch == 'x86-wdk':
        check_catalogs(image.imports(), X86_WDK_SYSTEMS, disk_catalog)
        print('%s: DriverEntry and nine export RVAs match the map, imports in %s' % (
            path, ' '.join(X86_WDK_SYSTEMS)))
    else:
        systems = check_amd64_imports(image.imports(), ALLOW.read_text(encoding='ascii'), disk_catalog)
        print('%s: DriverEntry and nine export RVAs match the map, %d imports listed and in %s' % (
            path, len(image.imports()), ' '.join(systems)))


def synthetic(arch, symbols):
    """A PE image with the nine exports, entry 0x1000 and one import,
    DbgPrint, and its map."""
    amd64 = arch == 'amd64'
    data = bytearray(0xa00)

    def put(fmt, offset, *values):
        struct.pack_into(fmt, data, offset, *values)

    data[:2] = b'MZ'
    put('<I', 0x3c, 0x80)
    data[0x80:0x84] = b'PE\0\0'
    opt, size = 0x98, 240 if amd64 else 224
    put('<HHIIIHH', 0x84, 0x8664 if amd64 else 0x14c, 1, 0, 0, 0, size, 2)
    put('<H', opt, 0x20b if amd64 else 0x10b)
    put('<I', opt + 16, 0x1000)
    put('<H', opt + 68, 1)
    put('<Q' if amd64 else '<I', opt + (24 if amd64 else 28), 0x10000)
    put('<IIIII', opt + (108 if amd64 else 92), 16, 0x1100, 0x300, 0x1400, 40)
    put('<8sIIII', opt + size, b'.text', 0x800, 0x1000, 0x800, 0x200)
    put('<IIIII', 0x314, 9, 9, 0x1140, 0x1180, 0x11c0)
    names = 0x400
    rows = [' 0001:%08x %s %08x f loader.obj' % (0x10, map_name(arch, 'DriverEntry', 'DriverEntry@8'),
                                                 0x11000)]
    for i, (name, symbol) in enumerate(symbols.items()):
        encoded = name.encode('ascii') + b'\0'
        data[names:names + len(encoded)] = encoded
        put('<I', 0x340 + 4 * i, 0x1001 + i)
        put('<I', 0x380 + 4 * i, names + 0xe00)
        put('<H', 0x3c0 + 2 * i, i)
        names += len(encoded)
        rows.append(' 0001:%08x %s %08x f loader.obj' % (i, map_name(arch, name, symbol), 0x11001 + i))
    put('<IIIII', 0x600, 0x1440, 0, 0, 0x1460, 0x1440)
    put('<Q' if amd64 else '<I', 0x640, 0x1480)
    data[0x660:0x66d] = b'ntoskrnl.exe\0'
    data[0x682:0x68b] = b'DbgPrint\0'
    return data, '\n'.join(rows) + '\n'


def refused(what, call):
    try:
        call()
    except ValueError:
        return
    raise ValueError('accepted ' + what)


def selftest():
    symbols = export_symbols()
    for arch in ('x86', 'amd64'):
        data, map_text = synthetic(arch, symbols)
        image = Image(data, arch)
        assert image.imports() == {'ntoskrnl.exe!DbgPrint'}
        check_entry(image, map_text, arch)
        check_exports(image, symbols, map_text, arch)
        dll = bytearray(data)
        struct.pack_into('<H', dll, 0x80 + 22, 0x2002)
        refused('an image with the PE DLL bit', lambda: Image(dll, arch))
        # an entry point inside .text that is not DriverEntry
        moved = bytearray(data)
        struct.pack_into('<I', moved, 0x98 + 16, 0x1004)
        refused('an entry point other than DriverEntry',
                lambda: check_entry(Image(moved, arch), map_text, arch))
        refused('a map without DriverEntry',
                lambda: check_entry(image, map_text.replace('DriverEntry', 'OtherEntry'), arch))
        struct.pack_into('<I', data, 0x340, 0x1200)
        refused('an incorrect export RVA', lambda: check_exports(Image(data, arch), symbols, map_text, arch))
    catalog = {('a', 'ntoskrnl.exp'): {'DbgPrint'}, ('b', 'ntoskrnl.exp'): {'DbgPrint', 'KeGetCurrentThread'}}
    lookup = lambda system, filename: catalog.get((system, filename))
    imports = {'ntoskrnl.exe!DbgPrint'}
    check_amd64_imports(imports, '# systems: a b\nntoskrnl.exe!DbgPrint\n', lookup)
    refused('an import a catalog lacks', lambda: check_amd64_imports(
        imports | {'ntoskrnl.exe!KeGetCurrentThread'},
        '# systems: a b\nntoskrnl.exe!DbgPrint\nntoskrnl.exe!KeGetCurrentThread\n', lookup))
    refused('an import of a module with no catalog', lambda: check_catalogs(
        {'hal.dll!KeGetCurrentIrql'}, ['a'], lookup))
    refused('a list with no systems line', lambda: check_amd64_imports(imports, 'ntoskrnl.exe!DbgPrint\n', lookup))
    refused('an import not in the list', lambda: check_amd64_imports(
        imports | {'ntoskrnl.exe!ZwClose'}, '# systems: a b\nntoskrnl.exe!DbgPrint\n', lookup))
    refused('a listed row not imported', lambda: check_amd64_imports(
        imports, '# systems: a b\nntoskrnl.exe!DbgPrint\nntoskrnl.exe!ZwClose\n', lookup))
    absent = SRC / 'build' / 'wdfldr-selftest-absent' / 'WDFLDR.SYS'
    for arch in ('x86', 'x86-wdk', 'amd64'):
        refused('a missing explicit image', lambda: check(arch, absent))
    _, systems = allow_list(ALLOW.read_text(encoding='ascii'))
    for system in systems:
        if disk_catalog(system, 'ntoskrnl.exp') is None:
            raise ValueError('no catalog for ' + system)
    print('wdfldr_image_test: synthetic PE32 and PE32+ checks passed')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('mode', choices=('selftest', 'x86', 'x86-wdk', 'amd64'))
    parser.add_argument('image', type=Path, nargs='?')
    args = parser.parse_args()
    try:
        if args.mode == 'selftest':
            selftest()
            check('x86', SRC / 'build/WDFLDR.SYS', explicit=False)
            check('amd64', SRC / 'build/wdfldr-wdk/amd64/WDFLDR.SYS', explicit=False)
            check('x86-wdk', SRC / 'build/wdfldr-wdk/x86/WDFLDR.SYS', explicit=False)
        else:
            if args.image is None:
                parser.error('an image path is required')
            check(args.mode, args.image)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, 'wdfldr_image_test: %s\n' % error)


if __name__ == '__main__':
    main()
