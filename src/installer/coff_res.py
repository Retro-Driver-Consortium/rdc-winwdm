"""Lays out a VMM object for the resident image, as the objcopy rule of
src/Makefile (build/%.res.o) does, for the objects MSVC 6.0 writes (design
record 0028, section 4.6).

    python coff_res.py IN.obj OUT.obj
    python coff_res.py selftest

.rdata, .bss and .data are renamed .text$const, .text$state and .text$data
and marked code, readable, writable and executable, their alignment kept, as
objcopy marks a section given alloc,load,code,contents; .bss is given zeros
in the file. Every other byte of meaning stays: the data, the relocations
(section-relative ones included), the symbols, which keep their names as
objcopy keeps them. Windows 3.x then finds the control procedure and its live
state in one object of the image.

A .debug$F section, the frame data MSVC 6.0 writes for some routines even
under -Oy-, is emptied: kept in its place with no data and no relocation, its
section symbol's length and relocation count 0, so that no other section or
symbol is renumbered. It is debugger information only (marked discardable);
GCC's objects carry none.

The object is refused, and nothing written, when it holds a communal symbol
(a file-scope variable with no initializer and no static, which a linker
places in a segment of its own), a section other than .text, .rdata, .data,
.bss, .drectve, .debug$F and the three renamed ones (every other .debug$*
among them), a COMDAT
section, a .drectve that names a library, or line numbers. Exit 0 when OUT
was written, 1 when refused.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import struct
import sys

RENAME = {b'.rdata': b'.text$const', b'.bss': b'.text$state', b'.data': b'.text$data'}
KEEP = (b'.text', b'.drectve') + tuple(RENAME.values())
FRAME = b'.debug$F'
# IMAGE_SCN_CNT_CODE, MEM_EXECUTE, MEM_READ, MEM_WRITE: what objcopy gives
# alloc,load,code,contents with no readonly (read from its output).
RES_FLAGS = 0x00000020 | 0x20000000 | 0x40000000 | 0x80000000
ALIGN_MASK = 0x00F00000
SCN_UNINIT = 0x00000080
SCN_COMDAT = 0x00001000
I386 = 0x14c


class Refused(Exception):
    pass


def _name(raw, strtab):
    raw = raw.rstrip(b'\0')
    if raw.startswith(b'/'):
        off = int(raw[1:])
        return strtab[off:strtab.index(b'\0', off)]
    return raw


def parse(data):
    machine, nsec, stamp, symptr, nsym, optsize, chars = struct.unpack_from('<HHIIIHH', data, 0)
    if machine != I386 or optsize != 0:
        raise Refused('not an i386 COFF object')
    stroff = symptr + nsym * 18
    strtab = data[stroff:stroff + struct.unpack_from('<I', data, stroff)[0]] if nsym else b'\0\0\0\0'
    secs = []
    for i in range(nsec):
        o = 20 + 40 * i
        raw, vsize, vaddr, size, praw, prel, pline, nrel, nline, flags = struct.unpack_from('<8sIIIIIIHHI', data, o)
        name = _name(raw, strtab)
        body = data[praw:praw + size] if praw else None
        secs.append({'name': name, 'vsize': vsize, 'vaddr': vaddr, 'size': size, 'body': body,
                     'relocs': data[prel:prel + 10 * nrel], 'nline': nline, 'flags': flags})
    syms = data[symptr:symptr + 18 * nsym]
    return {'stamp': stamp, 'chars': chars, 'secs': secs, 'syms': syms, 'nsym': nsym, 'strtab': strtab}


def check(obj):
    for s in obj['secs']:
        n = s['name']
        if n not in KEEP and n not in RENAME and n != FRAME:
            raise Refused('section %s' % n.decode('ascii', 'replace'))
        if s['flags'] & SCN_COMDAT:
            raise Refused('COMDAT section %s' % n.decode('ascii', 'replace'))
        if s['nline']:
            raise Refused('line numbers in %s' % n.decode('ascii', 'replace'))
        if n == b'.drectve' and s['body'] and b'defaultlib' in s['body'].lower():
            raise Refused('.drectve names a library')
    syms, i = obj['syms'], 0
    while i < obj['nsym']:
        raw, value, secno, typ, cls, naux = struct.unpack_from('<8sIhHBB', syms, 18 * i)
        # IMAGE_SYM_CLASS_EXTERNAL, undefined, a size: a communal.
        if cls == 2 and secno == 0 and value != 0:
            if raw[:4] == b'\0\0\0\0':
                name = obj['strtab'][struct.unpack_from('<I', raw, 4)[0]:]
                name = name[:name.index(b'\0')]
            else:
                name = raw.rstrip(b'\0')
            raise Refused('communal symbol %s' % name.decode('ascii', 'replace'))
        i += 1 + naux


def rewrite(data):
    try:
        obj = parse(data)
    except (struct.error, ValueError, IndexError):
        raise Refused('not a whole COFF object')
    check(obj)
    strtab = bytearray(obj['strtab'])
    nsec = len(obj['secs'])
    syms = bytearray(obj['syms'])
    frames = [n + 1 for n, s in enumerate(obj['secs']) if s['name'] == FRAME]
    i = 0
    while i < obj['nsym']:
        secno, cls, naux = struct.unpack_from('<hxxBB', syms, 18 * i + 12)
        # IMAGE_SYM_CLASS_STATIC with an auxiliary record: a section symbol.
        if secno in frames and cls == 3 and naux:
            struct.pack_into('<IH', syms, 18 * (i + 1), 0, 0)
        i += 1 + naux
    pos = 20 + 40 * nsec
    headers, bodies = [], []
    for s in obj['secs']:
        name, flags, body, relocs, size = s['name'], s['flags'], s['body'], s['relocs'], s['size']
        if name == FRAME:
            body, relocs, size = None, b'', 0
        if name in RENAME:
            if name == b'.bss':
                body = b'\0' * s['size']
            name = RENAME[name]
            flags = (flags & ALIGN_MASK) | RES_FLAGS
        if len(name) > 8:
            off = strtab.find(name + b'\0', 4)
            if off < 0:
                off = len(strtab)
                strtab += name + b'\0'
            raw = ('/%d' % off).encode('ascii')
        else:
            raw = name
        praw = prel = 0
        if body is not None and size:
            pos = (pos + 3) & ~3
            praw = pos
            bodies.append((pos, body))
            pos += len(body)
        if relocs:
            prel = pos
            bodies.append((pos, relocs))
            pos += len(relocs)
        headers.append(struct.pack('<8sIIIIIIHHI', raw.ljust(8, b'\0'), s['vsize'], s['vaddr'], size,
                                   praw, prel, 0, len(relocs) // 10, 0, flags))
    pos = (pos + 3) & ~3
    symptr = pos if obj['nsym'] else 0
    struct.pack_into('<I', strtab, 0, len(strtab))
    out = bytearray(struct.pack('<HHIIIHH', I386, nsec, obj['stamp'], symptr, obj['nsym'], 0, obj['chars']))
    for h in headers:
        out += h
    for at, b in bodies:
        out += b'\0' * (at - len(out))
        out += b
    out += b'\0' * (pos - len(out))
    out += syms
    out += strtab
    return bytes(out)


# The self-test: objects made here, each case read back or refused.
def _sym(name, value, secno, cls, naux=0):
    return struct.pack('<8sIhHBB', name.ljust(8, b'\0'), value, secno, 0, cls, naux)


def _secaux(length, nrel):
    return struct.pack('<IHHIHB3s', length, nrel, 0, 0, 0, 0, b'')


def make_object(sections, extra_syms=b'', extra_nsym=0):
    """sections: (name, flags, body or None, size, relocs as (offset, symbol index, type))."""
    nsec = len(sections)
    pos = 20 + 40 * nsec
    headers, blobs = b'', b''
    syms, nsym = b'', 0
    for i, (name, flags, body, size, relocs) in enumerate(sections):
        praw = prel = 0
        if body is not None:
            praw = pos + len(blobs)
            blobs += body
        rel = b''.join(struct.pack('<IIH', o, s, t) for o, s, t in relocs)
        if rel:
            prel = pos + len(blobs)
            blobs += rel
        headers += struct.pack('<8sIIIIIIHHI', name.ljust(8, b'\0'), 0, 0, size, praw, prel, 0, len(relocs), 0, flags)
        syms += _sym(name, 0, i + 1, 3, 1) + _secaux(size, len(relocs))
        nsym += 2
    syms += extra_syms
    nsym += extra_nsym
    symptr = pos + len(blobs)
    hdr = struct.pack('<HHIIIHH', I386, nsec, 0, symptr, nsym, 0, 0)
    return hdr + headers + blobs + syms + struct.pack('<I', 4)


TEXT = 0x60500020
RDATA = 0x40300040
DATA = 0xC0300040
BSS = 0xC0300080
# What MSVC 6.0 gives .debug$F: initialized data, no padding, 1-byte aligned,
# discardable, readable.
FRAME_FLAGS = 0x42100048


def _base_sections():
    # .text with a call into .data (DIR32 of the .data section symbol, index
    # 4) and one into .rdata (index 2): section-relative fixups.
    return [(b'.text', TEXT, b'\x90' * 12, 12, [(1, 4, 6), (6, 2, 6)]),
            (b'.rdata', RDATA, b'ROData!\0', 8, []),
            (b'.data', DATA, b'\x01\x02\x03\x04', 4, [(0, 0, 6)]),
            (b'.bss', BSS, None, 16, []),
            (b'.drectve', 0x00100A00, b'   ', 3, [])]


def selftest():
    failures = 0
    checks = 0

    def ok(cond, what):
        nonlocal failures, checks
        checks += 1
        if not cond:
            failures += 1
            print('FAIL', what)

    src = make_object(_base_sections(), _sym(b'_value', 0, 3, 2), 1)
    out = rewrite(src)
    a, b = parse(src), parse(out)
    names = [s['name'] for s in b['secs']]
    ok(names == [b'.text', b'.text$const', b'.text$data', b'.text$state', b'.drectve'], 'names %r' % names)
    for s0, s1 in zip(a['secs'], b['secs']):
        if s0['name'] in RENAME:
            ok(s1['flags'] == (s0['flags'] & ALIGN_MASK) | RES_FLAGS, 'flags of %r' % s1['name'])
            ok(not s1['flags'] & SCN_UNINIT, 'no uninitialized flag on %r' % s1['name'])
        else:
            ok(s1['flags'] == s0['flags'], 'flags of %r kept' % s1['name'])
        ok(s1['relocs'] == s0['relocs'], 'relocations of %r' % s1['name'])
        ok(s1['size'] == s0['size'], 'size of %r' % s1['name'])
        if s0['name'] == b'.bss':
            ok(s1['body'] == b'\0' * 16, 'zeros for .bss')
        else:
            ok(s1['body'] == s0['body'], 'data of %r' % s1['name'])
    ok(b['syms'] == a['syms'], 'symbols kept')
    ok(rewrite(out) == out, 'a rewritten object is rewritten to the same bytes')
    # Long names through the string table: a name of eight or more bytes.
    ok(b'.text$const\0' in b['strtab'] and b'.text$state\0' in b['strtab'], 'long names in the string table')

    def refused(data, what):
        try:
            rewrite(data)
        except Refused:
            ok(True, what)
        else:
            ok(False, what + ' not refused')

    refused(make_object(_base_sections(), _sym(b'_common', 4, 0, 2), 1), 'communal symbol')
    # .debug$F (section 6, its symbol 10) between .drectve and a further
    # .data, with a relocation into .text: emptied, nothing renumbered.
    fsrc = make_object(_base_sections() + [(FRAME, FRAME_FLAGS, b'\x07' * 16, 16, [(0, 0, 7)]),
                                           (b'.data', DATA, b'\x05' * 4, 4, [])], _sym(b'_f', 0, 7, 2), 1)
    fa, fb = parse(fsrc), parse(rewrite(fsrc))
    ok([s['name'] for s in fb['secs']][5:] == [FRAME, b'.text$data'], 'sections after .debug$F in their places')
    ok(fb['secs'][5]['size'] == 0 and not fb['secs'][5]['relocs'] and fb['secs'][5]['body'] is None,
       '.debug$F emptied')
    ok(fb['secs'][5]['flags'] == FRAME_FLAGS, 'flags of .debug$F kept')
    ok(fb['secs'][6]['body'] == b'\x05' * 4, 'the section after .debug$F kept')
    ok(fb['nsym'] == fa['nsym'], 'no symbol taken out')
    ok(fb['syms'][:18 * 11] == fa['syms'][:18 * 11], 'symbols up to the .debug$F section symbol kept')
    ok(struct.unpack_from('<IH', fb['syms'], 18 * 11) == (0, 0), '.debug$F length and relocations 0 in its symbol')
    ok(fb['syms'][18 * 11 + 6:18 * 12] == fa['syms'][18 * 11 + 6:18 * 12], 'rest of its auxiliary record kept')
    ok(fb['syms'][18 * 12:] == fa['syms'][18 * 12:], 'symbols after it kept')
    ok(rewrite(rewrite(fsrc)) == rewrite(fsrc), 'an emptied .debug$F rewritten to the same bytes')
    for bad in (b'.debug$S', b'.debug$T', b'.CRT$XCU', b'.text$mn', b'.tls'):
        refused(make_object(_base_sections() + [(bad, DATA, b'\0' * 4, 4, [])]), 'section %r' % bad)
    refused(make_object([(b'.text', TEXT | SCN_COMDAT, b'\x90', 1, [])]), 'COMDAT section')
    refused(make_object([(b'.drectve', 0x00100A00, b'-defaultlib:LIBC ', 17, [])]), '.drectve naming a library')
    refused(struct.pack('<H', 0x8664) + src[2:], 'machine')
    refused(src[:200], 'cut short')
    # An external symbol defined in a section and an undefined one of size 0
    # are not communals.
    ext = make_object(_base_sections(), _sym(b'_ext', 0, 1, 2) + _sym(b'_undef', 0, 0, 2), 2)
    ok(parse(rewrite(ext))['syms'] == parse(ext)['syms'], 'external and undefined symbols kept')
    print('coff_res selftest: %d checks, %d failures' % (checks, failures))
    return 1 if failures else 0


def main(argv):
    if argv == ['selftest']:
        return selftest()
    if len(argv) != 2:
        print(__doc__.split('\n\n')[1])
        return 1
    with open(argv[0], 'rb') as f:
        data = f.read()
    try:
        out = rewrite(data)
    except Refused as e:
        print('coff_res: %s refused: %s' % (argv[0], e))
        return 1
    with open(argv[1], 'wb') as f:
        f.write(out)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
