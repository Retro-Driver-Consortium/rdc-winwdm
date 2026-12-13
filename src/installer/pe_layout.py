"""Lays a PE driver image out so that its file layout is its virtual layout,
for the images the 98 family's own loader (PELDR, through NTKERN) loads.

PELDR places each section at the image base plus the section's
PointerToRawData, not at its VirtualAddress (design record 0084, section
3.1), discards the discardable sections after the load, and leaves the part
of a data section past its file-backed bytes unzeroed (the Windows Me reading
of WKW69T.SYS, docs/testing/wdm-600-9x-readings.md). An MSVC driver link
places the zero-initialized data at the end of .data, past the file-backed
bytes; once it reaches a new page, the next section's file offset lies a page
below its address. In WKN6R.SYS that put the discardable INIT section's bytes
over the tail of .data, and on Windows Me the static list head there held
foreign text when the vendor's NdisMRegisterMiniportDriver walked it (page
fault 0E in findDriver, record 0119).

lay(data) gives every section raw data at its own address, padded with zeros
to its virtual size rounded up to the section alignment, so that no section
shares a page with another, every byte of data is file-backed and zero, and
the loader's placement and the image's addresses agree. The headers, the
section bytes, the entry point, the relocations, SizeOfImage and every RVA
are unchanged. FileAlignment must already equal SectionAlignment (the
repository's links use -align:4096 -filealign:4096). An image with a
certificate or debug directory, sections out of order or overlapping, or
bytes after its last section is refused. The checksum is left to the caller.

    python3 installer/pe_layout.py selftest
    python3 installer/pe_layout.py check IMAGE...
"""
import struct
import sys

SCN_CNT_CODE = 0x20
SCN_CNT_INITIALIZED_DATA = 0x40
SCN_CNT_UNINITIALIZED_DATA = 0x80


class LayoutError(Exception):
    pass


def _align(value, alignment):
    return (value + alignment - 1) // alignment * alignment


def _headers(data):
    if len(data) < 0x40 or data[:2] != b'MZ':
        raise LayoutError('not an MZ image')
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if pe + 24 > len(data) or data[pe:pe + 4] != b'PE\0\0':
        raise LayoutError('not a PE image')
    count, = struct.unpack_from('<H', data, pe + 6)
    optional_size, = struct.unpack_from('<H', data, pe + 20)
    optional = pe + 24
    if optional_size < 96 or optional + optional_size > len(data):
        raise LayoutError('missing or truncated optional header')
    if not count:
        raise LayoutError('image has no sections')
    magic, = struct.unpack_from('<H', data, optional)
    if magic != 0x10b:
        raise LayoutError('not a PE32 image')
    table = optional + optional_size
    if table + 40 * count > len(data):
        raise LayoutError('section table past the end of the file')
    return pe, optional, optional_size, table, count


def sections(data):
    """(name, virtual size, address, raw size, raw pointer, characteristics) of each section."""
    _, _, _, table, count = _headers(data)
    out = []
    for i in range(count):
        name, vsize, address, rsize, rptr = struct.unpack_from('<8sIIII', data, table + 40 * i)
        characteristics, = struct.unpack_from('<I', data, table + 40 * i + 36)
        out.append((name.rstrip(b'\0').decode('ascii', 'replace'), vsize, address, rsize, rptr, characteristics))
    return out


def mismatches(data):
    """The sections whose file layout differs from their virtual layout: a raw
    pointer not at the address, or data past the file-backed bytes."""
    _, optional, _, _, _ = _headers(data)
    alignment, file_alignment = struct.unpack_from('<II', data, optional + 32)
    if alignment < 0x200 or alignment & (alignment - 1):
        raise LayoutError('invalid section alignment %x' % alignment)
    found = []
    if file_alignment != alignment:
        found.append('file alignment %x, section alignment %x' % (file_alignment, alignment))
    for name, vsize, address, rsize, rptr, _ in sections(data):
        if rptr != address:
            found.append('%s raw at %x, address %x' % (name, rptr, address))
        elif rsize != _align(vsize, alignment):
            found.append('%s file-backed %x of %x' % (name, rsize, _align(vsize, alignment)))
        elif rsize and rptr + rsize > len(data):
            found.append('%s raw data past the end of the file' % name)
    return found


def lay(data):
    """The image laid with its file layout equal to its virtual layout (see the module's text)."""
    data = bytes(data)
    pe, optional, optional_size, table, count = _headers(data)
    section_alignment, file_alignment = struct.unpack_from('<II', data, optional + 32)
    size_of_image, size_of_headers = struct.unpack_from('<II', data, optional + 56)
    directories, = struct.unpack_from('<I', data, optional + 92)
    if section_alignment != file_alignment or section_alignment < 0x200 or section_alignment & (section_alignment - 1):
        raise LayoutError('file alignment %x differs from section alignment %x' % (file_alignment, section_alignment))
    for index, what in ((4, 'certificate'), (6, 'debug')):
        if directories > index and optional + 96 + 8 * index + 8 <= optional + optional_size:
            address, size = struct.unpack_from('<II', data, optional + 96 + 8 * index)
            if address or size:
                raise LayoutError('image has a %s directory' % what)
    rows = sections(data)
    out = bytearray(data[:_align(size_of_headers, section_alignment)])
    if len(out) < size_of_headers or len(out) > rows[0][2]:
        raise LayoutError('headers overlap the first section')
    end_of_file = size_of_headers
    code = initialized = 0
    previous_end = len(out)
    for i, (name, vsize, address, rsize, rptr, characteristics) in enumerate(rows):
        span = _align(max(vsize, rsize), section_alignment)
        if address % section_alignment or address < previous_end:
            raise LayoutError('section %s out of order or off the alignment' % name)
        if rsize and (rptr + rsize > len(data) or rptr < size_of_headers):
            raise LayoutError('section %s raw data outside the file' % name)
        if rsize > _align(vsize, section_alignment):
            raise LayoutError('section %s raw data longer than its pages' % name)
        for other in rows[:i]:
            if rsize and other[3] and rptr < other[4] + other[3] and other[4] < rptr + rsize:
                raise LayoutError('section %s raw data overlaps %s' % (name, other[0]))
        out.extend(b'\0' * (address - len(out)))
        out.extend(data[rptr:rptr + rsize])
        out.extend(b'\0' * (address + span - len(out)))
        row = table + 40 * i
        struct.pack_into('<II', out, row + 16, span, address)
        if characteristics & SCN_CNT_UNINITIALIZED_DATA:
            characteristics = (characteristics & ~SCN_CNT_UNINITIALIZED_DATA) | SCN_CNT_INITIALIZED_DATA
            struct.pack_into('<I', out, row + 36, characteristics)
        if characteristics & SCN_CNT_CODE:
            code += span
        if characteristics & SCN_CNT_INITIALIZED_DATA:
            initialized += span
        previous_end = address + span
        if rsize:
            end_of_file = max(end_of_file, rptr + rsize)
    if len(data) > end_of_file:
        raise LayoutError('bytes after the last section')
    if previous_end > size_of_image:
        raise LayoutError('sections past SizeOfImage')
    # The optional header's size sums follow the raw sizes, as a link writes them.
    struct.pack_into('<III', out, optional + 4, code, initialized, 0)
    return bytes(out)


# ---------------------------------------------------------------------------
# selftest: a synthetic image in the shape of WKN6R.SYS
# ---------------------------------------------------------------------------

def _image(rows, entry=0x1010, tail=b'', directories=None):
    """rows: (name, vsize, address, raw bytes, characteristics); file layout as MSVC's link gives it."""
    alignment = 0x1000
    header = bytearray(alignment)
    header[:2] = b'MZ'
    struct.pack_into('<I', header, 0x3c, 0x80)
    pe = 0x80
    header[pe:pe + 4] = b'PE\0\0'
    struct.pack_into('<HH', header, pe + 4, 0x14c, len(rows))
    struct.pack_into('<H', header, pe + 20, 224)
    optional = pe + 24
    struct.pack_into('<H', header, optional, 0x10b)
    struct.pack_into('<I', header, optional + 16, entry)
    struct.pack_into('<I', header, optional + 28, 0x10000)
    struct.pack_into('<II', header, optional + 32, alignment, alignment)
    last = rows[-1]
    struct.pack_into('<II', header, optional + 56, _align(last[2] + last[1], alignment), alignment)
    struct.pack_into('<I', header, optional + 92, 16)
    for index, (address, size) in (directories or {}).items():
        struct.pack_into('<II', header, optional + 96 + 8 * index, address, size)
    table = optional + 224
    body = bytearray()
    pointer = alignment
    for i, (name, vsize, address, raw, characteristics) in enumerate(rows):
        rsize = _align(len(raw), alignment) if raw else 0
        struct.pack_into('<8sIIII', header, table + 40 * i, name.encode('ascii'), vsize, address, rsize,
                         pointer if raw else 0)
        struct.pack_into('<I', header, table + 40 * i + 36, characteristics)
        body.extend(raw + b'\0' * (rsize - len(raw)))
        pointer += rsize
    return bytes(header + body + tail)


def _shape():
    text = bytes(range(1, 256)) * 4
    data = b'D' * 0x1fa6
    init = b'I' * 0xbf0
    reloc = b'R' * 0xc2e
    rows = [('.text', len(text), 0x1000, text, 0x60000020),
            ('.data', 0x253d, 0x2000, data, 0xc8000040),          # zero-initialized tail past 0x4000
            ('INIT', len(init), 0x5000, init, 0xe2000020),
            ('.reloc', len(reloc), 0x6000, reloc, 0x42000040)]
    return _image(rows), rows


def selftest():
    failures = []

    def check(what, ok):
        print('  %-60s %s' % (what, 'ok' if ok else 'FAILED'))
        if not ok:
            failures.append(what)

    image, rows = _shape()
    check('the MSVC shape has INIT and .reloc a page below their addresses',
          [m.split()[0] for m in mismatches(image)] == ['.data', 'INIT', '.reloc'])
    laid = lay(image)
    check('the laid image has no mismatch', mismatches(laid) == [])
    check('truncated raw data fails the layout check',
          mismatches(laid[:-1]) == ['.reloc raw data past the end of the file'])
    for name, vsize, address, raw, _ in rows:
        got = laid[address:address + len(raw)]
        check('%s bytes at its address' % name, got == raw)
        check('%s padded with zeros to its pages' % name,
              not any(laid[address + len(raw):_align(address + vsize, 0x1000)]))
    check('.data tail past its file-backed bytes is zero', laid[0x2000 + 0x1fa6:0x5000] == b'\0' * (0x5000 - 0x3fa6))
    check('INIT no longer shares a page with .data', laid[0x4000:0x5000] == b'\0' * 0x1000)
    optional = 0x80 + 24
    check('headers, entry and SizeOfImage unchanged but the size sums',
          laid[:optional + 4] == image[:optional + 4] and
          laid[optional + 16:optional + 224] == image[optional + 16:optional + 224])
    check('the size sums follow the laid sections',
          struct.unpack_from('<III', laid, optional + 4) == (0x1000 + 0x1000, 0x3000 + 0x1000, 0))
    check('the file length is SizeOfImage', len(laid) == struct.unpack_from('<I', image, 0x80 + 24 + 56)[0])
    check('laying a laid image changes nothing', lay(laid) == laid)

    refusals = [
        ('a file alignment of 200h', bytearray(image), lambda b: struct.pack_into('<I', b, 0x80 + 24 + 36, 0x200)),
        ('a debug directory', bytearray(image), lambda b: struct.pack_into('<II', b, 0x80 + 24 + 96 + 48, 0x2000, 0x1c)),
        ('a certificate directory', bytearray(image), lambda b: struct.pack_into('<II', b, 0x80 + 24 + 96 + 32, 0x7000, 8)),
        ('bytes after the last section', bytearray(image + b'X'), lambda b: None),
        ('sections out of order', bytearray(image),
         lambda b: struct.pack_into('<I', b, 0x80 + 24 + 224 + 40 * 2 + 12, 0x2000)),
        ('a section off the alignment', bytearray(image),
         lambda b: struct.pack_into('<I', b, 0x80 + 24 + 224 + 40 * 3 + 12, 0x6100)),
        ('not a PE image', bytearray(image), lambda b: b.__setitem__(slice(0x80, 0x82), b'NE')),
        ('raw data and no virtual size', bytearray(image),
         lambda b: struct.pack_into('<I', b, 0x80 + 24 + 224 + 40 * 2 + 8, 0)),
        ('overlapping raw data', bytearray(image),
         lambda b: struct.pack_into('<I', b, 0x80 + 24 + 224 + 40 * 3 + 20,
                                    struct.unpack_from('<I', b, 0x80 + 24 + 224 + 40 * 2 + 20)[0])),
        ('a zero byte after the last section', bytearray(image + b'\0'), lambda b: None),
    ]
    for what, altered, change in refusals:
        change(altered)
        try:
            lay(bytes(altered))
            check('refuses ' + what, False)
        except LayoutError:
            check('refuses ' + what, True)
    if failures:
        print('pe_layout selftest FAILED: %d' % len(failures))
        return 1
    print('pe_layout selftest passed')
    return 0


def main(argv):
    if argv[:1] == ['selftest']:
        return selftest()
    if argv[:1] == ['check'] and argv[1:]:
        bad = 0
        for path in argv[1:]:
            with open(path, 'rb') as f:
                found = mismatches(f.read())
            if found:
                bad = 1
                print('%s: file layout differs from the virtual layout: %s' % (path, '; '.join(found)))
        return bad
    print(__doc__.strip().splitlines()[-2].strip())
    print(__doc__.strip().splitlines()[-1].strip())
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
