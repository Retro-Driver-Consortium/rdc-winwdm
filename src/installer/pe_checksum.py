"""Writes the PE image checksum (the IMAGEHLP CheckSumMappedFile algorithm)
into the optional header of each file given. NT 3.1 refuses DLLs loaded by
system processes and boot drivers whose checksum does not match
(STOP c0000221, Bad Image Checksum)."""
import struct
import sys


def checksum(data, offset):
    total = 0
    size = len(data)
    padded = bytearray(data)
    # The field can straddle word boundaries when the PE header is unaligned.
    struct.pack_into('<I', padded, offset, 0)
    if size & 1:
        padded.append(0)
    for i in range(0, len(padded), 2):
        total += padded[i] | (padded[i + 1] << 8)
        total = (total & 0xffff) + (total >> 16)
    total = (total & 0xffff) + (total >> 16)
    return (total + size) & 0xffffffff


def main(paths):
    for path in paths:
        with open(path, 'rb') as f:
            data = bytearray(f.read())
        offset = struct.unpack_from('<I', data, 0x3c)[0] + 24 + 64
        struct.pack_into('<I', data, offset, 0)
        struct.pack_into('<I', data, offset, checksum(bytes(data), offset))
        with open(path, 'wb') as f:
            f.write(data)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
