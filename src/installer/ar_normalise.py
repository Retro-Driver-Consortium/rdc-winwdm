#!/usr/bin/env python3
"""Normalise volatile fields in the SDK's COFF and Watcom OMF libraries.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile


AR_MAGIC = b"!<arch>\n"
# PE/COFF Archive File Headers, including the linker and long-name members.
AR_FIELDS = ((16, 12, 10, b"0"), (28, 6, 10, b"0"), (34, 6, 10, b"0"),
             (40, 8, 8, b"100644"))
AR_INDEX = {b"/", b"//", b"/SYM64/", b"__.SYMDEF", b"__.SYMDEF SORTED"}
# PE/COFF File Header and Import Header. Bigobj also uses the import signature
# and shares the timestamp position in its anonymous object header.
COFF_HEADERS = {0x014C: (20, 4), 0x8664: (20, 4), 0xAA64: (20, 4), 0xFFFF0000: (20, 8)}
# Watcom COMENT: dependency files hold a DOS date/time, and linker directive
# 'T' holds the module time. Both fields are four bytes.
OMF_DEPENDENCY = b"\x80\xe9"
OMF_MODULE_TIME = b"\xc0\xfeT"
OMF_STAMPS = (OMF_DEPENDENCY, OMF_MODULE_TIME)


def number(field, base, required=False):
    digits = field.strip(b" ")
    valid = b"01234567" if base == 8 else b"0123456789"
    if (required and not digits) or any(byte not in valid for byte in digits):
        raise ValueError("invalid archive header number")
    return int(digits, base) if digits else 0


def normalise_ar(data):
    pos = len(AR_MAGIC)
    while pos < len(data):
        start = pos + 60
        if start > len(data) or data[start - 2:start] != b"`\n":
            raise ValueError("invalid archive member header")
        size = number(data[pos + 48:pos + 58], 10, required=True)
        end = start + size
        if end > len(data) or (size % 2 and data[end:end + 1] != b"\n"):
            raise ValueError("truncated archive member or invalid padding")
        name = bytes(data[pos:pos + 16]).rstrip(b" ")
        if name.startswith(b"#1/"):
            length = number(name[3:], 10, required=True)
            if not 0 < length <= size:
                raise ValueError("invalid BSD archive member name")
            name = bytes(data[start:start + length]).rstrip(b"\0")
            start += length
        if not name:
            raise ValueError("empty archive member name")
        if name not in AR_INDEX:
            if end - start < 4:
                raise ValueError("truncated COFF member")
            signature, = struct.unpack_from("<I", data, start)
            layout = COFF_HEADERS.get(signature) or COFF_HEADERS.get(signature & 0xFFFF)
            if layout is None or end - start < layout[0]:
                raise ValueError("invalid COFF member header")
            struct.pack_into("<I", data, start + layout[1], 0)
        for offset, width, base, value in AR_FIELDS:
            field = pos + offset
            number(data[field:field + width], base)
            data[field:field + width] = value.ljust(width, b" ")
        pos = end + size % 2


def normalise_omf(data):
    if len(data) < 10:
        raise ValueError("truncated OMF library header")
    page, dictionary, blocks = struct.unpack_from("<HIH", data, 1)
    page += 3
    if (page < 16 or page & (page - 1) or not page < dictionary <= len(data)
            or dictionary % 512 or dictionary + blocks * 512 != len(data)):
        raise ValueError("invalid OMF library header")
    pos = page
    in_module = False
    while pos + 3 <= dictionary:
        kind, size = struct.unpack_from("<BH", data, pos)
        start = pos + 3
        end = start + size
        if not size or end > dictionary:
            break
        if kind == 0xF1 and not in_module and end == dictionary:
            return
        if not in_module:
            if kind not in (0x80, 0x82):  # THEADR, LHEADR
                raise ValueError("missing OMF module header")
            in_module = True
        elif kind in (0x8A, 0x8B):  # MODEND
            in_module = False
            end = (end + page - 1) & -page
        elif kind == 0x88:  # COMENT
            payload = data[start:end - 1]
            for prefix in OMF_STAMPS:
                if not payload.startswith(prefix) or payload == OMF_DEPENDENCY:
                    continue  # Watcom ends the dependency list with an empty record.
                stamp = start + len(prefix)
                if stamp + 4 > end - 1:
                    raise ValueError("truncated OMF timestamp")
                if prefix == OMF_MODULE_TIME and stamp + 4 != end - 1:
                    raise ValueError("invalid OMF module timestamp")
                data[stamp:stamp + 4] = b"\0" * 4
                data[end - 1] = -sum(data[pos:end - 1]) & 0xFF
        pos = end
    raise ValueError("truncated OMF library or missing end record")


def normalise(data):
    result = bytearray(data)
    if result.startswith(AR_MAGIC):
        normalise_ar(result)
    elif result.startswith(b"\xF0"):
        normalise_omf(result)
    else:
        raise ValueError("unknown library format")
    return bytes(result)


def normalise_file(path):
    target = Path(path).resolve()
    temporary = None
    try:
        original = target.read_bytes()
        result = normalise(original)
        if result != original:
            with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as stream:
                temporary = Path(stream.name)
                stream.write(result)
            if os.name != "nt":
                shutil.copymode(target, temporary)
            os.replace(temporary, target)
            temporary = None
    except (OSError, ValueError) as error:
        raise SystemExit(f"ar_normalise: {path}: {error}") from error
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


if __name__ == "__main__":
    for library in sys.argv[1:]:
        normalise_file(library)

