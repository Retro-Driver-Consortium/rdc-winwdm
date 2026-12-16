"""Clear link timestamps in PE32 and PE32+ images before hashing them.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from pe_checksum import checksum


# Offsets from each record's start, from the PE/COFF specification and
# CodeView's NB10 PDB 2.0 header (signature, offset, timestamp, age).
STAMP_FIELDS = {
    "coff": 4,
    "debug": 4,
    "resource": 4,
    "nb10": 8,
}
DIRECTORY_OFFSET = {0x10B: 96, 0x20B: 112}


def stamp_offsets(data):
    """Return the checksum offset and every timestamp offset in a PE image."""
    if data[:2] != b"MZ" or len(data) < 64:
        raise ValueError("missing DOS header")
    pe, = struct.unpack_from("<I", data, 0x3C)
    if pe < 64 or pe + 24 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("missing PE header")
    coff = pe + 4
    opt = pe + 24
    section_count, = struct.unpack_from("<H", data, coff + 2)
    opt_size, = struct.unpack_from("<H", data, coff + 16)
    sections = opt + opt_size
    if opt_size < 2 or sections + section_count * 40 > len(data):
        raise ValueError("truncated PE headers")
    magic, = struct.unpack_from("<H", data, opt)
    directory = DIRECTORY_OFFSET.get(magic)
    if directory is None or opt_size < directory:
        raise ValueError("invalid PE optional header")
    directories, = struct.unpack_from("<I", data, opt + directory - 4)
    if directories > (opt_size - directory) // 8:
        raise ValueError("truncated PE data directories")
    headers_size, = struct.unpack_from("<I", data, opt + 60)
    ranges = [struct.unpack_from("<III", data, sections + 40 * i + 12)
              for i in range(section_count)]

    def file_offset(rva, size):
        if rva and rva + size <= min(headers_size, len(data)):
            return rva
        for va, raw_size, raw in ranges:
            delta = rva - va
            if raw and 0 <= delta and delta + size <= raw_size and raw + delta + size <= len(data):
                return raw + delta
        raise ValueError("PE directory or record has no file data")

    def directory_entry(index):
        if index < directories:
            return struct.unpack_from("<II", data, opt + directory + index * 8)
        return 0, 0

    def directory_range(index):
        rva, size = directory_entry(index)
        if not size:
            return 0, 0
        if not rva:
            raise ValueError("PE directory has a nonzero size and zero RVA")
        return file_offset(rva, size), size

    if any(directory_entry(4)):
        raise ValueError("signed image")

    records = [("coff", coff)]
    debug, size = directory_range(6)
    if size % 28:
        raise ValueError("truncated PE debug directory")
    for entry in range(debug, debug + size, 28):
        records.append(("debug", entry))
        kind, length, rva, raw = struct.unpack_from("<IIII", data, entry + 12)
        if kind != 2:  # IMAGE_DEBUG_TYPE_CODEVIEW
            continue
        if length < 4:
            raise ValueError("truncated CodeView signature")
        start = file_offset(rva, length) if rva or not raw else raw
        if rva and raw and start != raw:
            raise ValueError("CodeView RVA and file pointer disagree")
        if start + length > len(data):
            raise ValueError("truncated CodeView record")
        signature = data[start:start + 4]
        if signature == b"NB10":
            if length < 16:
                raise ValueError("truncated NB10 header")
            records.append(("nb10", start))
        elif signature == b"RSDS":
            if length < 24:  # Signature, GUID and age.
                raise ValueError("truncated RSDS header")
        else:
            raise ValueError("unknown CodeView signature")

    resource, size = directory_range(2)
    pending = [(0, False)] if size else []
    ancestors = set()
    visited = set()
    while pending:
        relative, leaving = pending.pop()
        if leaving:
            ancestors.remove(relative)
            visited.add(relative)
            continue
        if relative in ancestors:
            raise ValueError("PE resource directory loop")
        if relative in visited:
            continue
        ancestors.add(relative)
        pending.append((relative, True))
        if relative + 16 > size:
            raise ValueError("truncated PE resource directory")
        entry = resource + relative
        records.append(("resource", entry))
        named, ids = struct.unpack_from("<HH", data, entry + 12)
        if relative + 16 + (named + ids) * 8 > size:
            raise ValueError("truncated PE resource entries")
        for i in range(named + ids):
            child, = struct.unpack_from("<I", data, entry + 20 + i * 8)
            if child & 0x80000000:
                pending.append((child & 0x7FFFFFFF, False))
    return opt + 64, [start + STAMP_FIELDS[kind] for kind, start in records]


def normalise(data):
    checksum_at, stamps = stamp_offsets(data)
    result = bytearray(data)
    for offset in stamps:
        struct.pack_into("<I", result, offset, 0)
    struct.pack_into("<I", result, checksum_at, checksum(result, checksum_at))
    return bytes(result)


def normalise_file(path):
    path = Path(path)
    try:
        target = path.resolve()
        original = target.read_bytes()
        result = normalise(original)
        if result == original:
            return
        temporary = None
        try:
            with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as stream:
                temporary = Path(stream.name)
                stream.write(result)
                stream.flush()
                os.fsync(stream.fileno())
            if os.name != "nt":
                shutil.copymode(target, temporary)
            os.replace(temporary, target)
            temporary = None
        finally:
            if temporary is not None:
                temporary.unlink(missing_ok=True)
    except (OSError, ValueError) as error:
        raise SystemExit(f"pe_normalise: {path}: {error}") from error


if __name__ == "__main__":
    for image in sys.argv[1:]:
        normalise_file(image)
