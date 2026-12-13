"""Read Windows' own BCrypt (bcrypt.dll) for the parts of the contract that
Microsoft's documentation does not state, the expected answers of
qa/wkcng_test.c (design record 0116; docs/testing/cng-contract.md).

    python -I -B src/qa/cng_contract_probe.py

Runs on Windows only (ctypes over bcrypt.dll); not run by make check. It
prints one line per reading. Handles it passes are real ones or NULL: a
pointer to anything else makes Windows' BCrypt fault, as it checks none.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import ctypes as C

B = C.WinDLL("bcrypt")
W = C.c_wchar_p


def st(r):
    return "0x%08x" % (r & 0xFFFFFFFF)


def check(r):
    if r:
        raise OSError(st(r))


def aes_key(mode, secret=b"k" * 16):
    alg = C.c_void_p()
    check(B.BCryptOpenAlgorithmProvider(C.byref(alg), W("AES"), None, 0))
    if mode:
        value = (mode + "\0").encode("utf-16le")
        check(B.BCryptSetProperty(alg, W("ChainingMode"), value, len(value), 0))
    key = C.c_void_p()
    check(B.BCryptGenerateSymmetricKey(alg, C.byref(key), None, 0, secret, len(secret), 0))
    return alg, key


def enc(key, data, iv=None, flags=0, out_len=None):
    out = C.create_string_buffer(out_len or len(data) + 16)
    got = C.c_ulong()
    ivb = C.create_string_buffer(iv, len(iv)) if iv is not None else None
    r = B.BCryptEncrypt(key, data, len(data), None, ivb, len(iv) if iv else 0, out, len(out), C.byref(got), flags)
    return r, out.raw[:got.value], (ivb.raw if ivb is not None else None)


def dec(key, data, iv=None, flags=0, out_len=None):
    n = len(data) if out_len is None else out_len
    out = C.create_string_buffer(max(n, 1))
    got = C.c_ulong()
    ivb = C.create_string_buffer(iv, len(iv)) if iv is not None else None
    r = B.BCryptDecrypt(key, data, len(data), None, ivb, len(iv) if iv else 0, out, n, C.byref(got), flags)
    return r, out.raw[:got.value], got.value


def xor(a, b):
    return bytes(x ^ y for x, y in zip(a, b))


def main():
    _, ecb = aes_key("ChainingModeECB")
    E = lambda block: enc(ecb, block)[1][:16]
    data = bytes(range(32))

    # The chaining value of a call with no IV.
    _, k = aes_key(None)
    r1, c1, _ = enc(k, data[:16])
    r2, c2, _ = enc(k, data[16:])
    print("null-iv first block = ECB (zero IV):", c1 == E(data[:16]))
    print("null-iv second block chained from the first:", c2 == E(xor(data[16:], c1)))
    _, k = aes_key(None)
    enc(k, data[:16])
    _, ce, ivout = enc(k, data[:16], iv=b"\x55" * 16)
    _, cn, _ = enc(k, data[:16])
    print("a call with an IV sets the key's value:", cn == E(xor(data[:16], ce)), "; IV buffer = last block:", ivout == ce)
    _, k = aes_key(None)
    _, c1, _ = enc(k, data[:16])
    rf, _, _ = enc(k, data[:15])
    _, c2, _ = enc(k, data[:16])
    print("a refused call (%s) leaves the value:" % st(rf), c2 == E(xor(data[:16], c1)))

    # Sizes, padding and statuses.
    _, k = aes_key(None)
    got = C.c_ulong()
    for n, fl in ((16, 0), (15, 0), (0, 0), (15, 1), (16, 1), (0, 1)):
        got.value = 0
        r = B.BCryptEncrypt(k, data, n, None, None, 0, None, 0, C.byref(got), fl)
        got2 = C.c_ulong()
        r2 = B.BCryptDecrypt(k, data, n, None, None, 0, None, 0, C.byref(got2), fl)
        print("size query n=%d pad=%d: encrypt %s %d, decrypt %s %d" % (n, fl, st(r), got.value, st(r2), got2.value))
    print("encrypt 32 into 16:", st(enc(k, data, out_len=16)[0]))
    print("decrypt IV of 15:", st(dec(k, data[:16], iv=b"\0" * 15)[0]), "; of 17:", st(dec(k, data[:16], iv=b"\0" * 17)[0]))
    print("ECB with an IV:", st(enc(ecb, data[:16], iv=b"\0" * 16)[0]))
    print("flags 2 (not padding):", st(enc(ecb, data[:16], flags=2)[0]))
    r, ct, _ = enc(k, b"p" * 20, iv=b"\0" * 16, flags=1)
    print("padded 20 -> %d bytes" % len(ct))
    for n in (20, 19):
        r, pt, g = dec(k, ct, iv=b"\0" * 16, flags=1, out_len=n)
        print("padded decrypt into %d: %s, %d" % (n, st(r), g))
    print("bad padding:", st(dec(ecb, data[:16], flags=1)[0]))

    # Properties.
    alg = C.c_void_p()
    check(B.BCryptOpenAlgorithmProvider(C.byref(alg), W("AES"), None, 0))
    for p in ("BlockLength", "ChainingMode", "KeyLengths", "AlgorithmName", "BlockSizeList", "KeyLength", "Bogus"):
        got.value = 0
        print("AES %s query: %s %d" % (p, st(B.BCryptGetProperty(alg, W(p), None, 0, C.byref(got), 0)), got.value))
    v = C.c_ulong()
    print("short buffer:", st(B.BCryptGetProperty(alg, W("BlockLength"), C.byref(v), 3, C.byref(got), 0)), got.value)
    for m in ("ChainingModeECB", "ChainingModeN/A", "Bogus"):
        value = (m + "\0").encode("utf-16le")
        print("set %s: %s" % (m, st(B.BCryptSetProperty(alg, W("ChainingMode"), value, len(value), 0))))
    print("open XYZ:", st(B.BCryptOpenAlgorithmProvider(C.byref(C.c_void_p()), W("XYZ"), None, 0)))
    print("open implementation Bogus:", st(B.BCryptOpenAlgorithmProvider(C.byref(C.c_void_p()), W("AES"), W("Bogus"), 0)))
    # Answers of later Windows that differ from the Windows 7 documentation.
    ol = C.c_ulong()
    check(B.BCryptGetProperty(alg, W("ObjectLength"), C.byref(ol), 4, C.byref(got), 0))
    obj = C.create_string_buffer(ol.value)
    print("key object one byte short:", st(B.BCryptGenerateSymmetricKey(alg, C.byref(C.c_void_p()), obj, ol.value - 1, b"k" * 16, 16, 0)))
    print("33-byte AES key:", st(B.BCryptGenerateSymmetricKey(alg, C.byref(C.c_void_p()), None, 0, b"k" * 33, 33, 0)))
    print("close flags 1:", st(B.BCryptCloseAlgorithmProvider(alg, 1)))
    print("close NULL:", st(B.BCryptCloseAlgorithmProvider(None, 0)))

    # Hashes.
    sha = C.c_void_p()
    check(B.BCryptOpenAlgorithmProvider(C.byref(sha), W("SHA1"), None, 0))
    h = C.c_void_p()
    check(B.BCryptCreateHash(sha, C.byref(h), None, 0, None, 0, 0))
    check(B.BCryptGetProperty(sha, W("ObjectLength"), C.byref(ol), 4, C.byref(got), 0))
    obj = C.create_string_buffer(ol.value)
    print("hash object one byte short:", st(B.BCryptCreateHash(sha, C.byref(C.c_void_p()), obj, ol.value - 1, None, 0, 0)))
    print("BCRYPT_HASH_REUSABLE_FLAG:", st(B.BCryptCreateHash(sha, C.byref(C.c_void_p()), None, 0, None, 0, 0x20)))
    print("secret on a plain hash:", st(B.BCryptCreateHash(sha, C.byref(C.c_void_p()), None, 0, b"abc", 3, 0)))
    out = C.create_string_buffer(21)
    B.BCryptHashData(h, b"abc", 3, 0)
    print("finish 19:", st(B.BCryptFinishHash(h, out, 19, 0)), "; 21:", st(B.BCryptFinishHash(h, out, 21, 0)))
    print("finish:", st(B.BCryptFinishHash(h, out, 20, 0)), out.raw[:20].hex())
    print("hash data after finish:", st(B.BCryptHashData(h, b"abc", 3, 0)),
          "; finish again:", st(B.BCryptFinishHash(h, out, 20, 0)), "; destroy:", st(B.BCryptDestroyHash(h)))


def more():
    """The padded call, the size query against the IV, key lengths, the IV
    property, calls of no block, the ChainingMode string and a finished hash."""
    _, ecb = aes_key("ChainingModeECB")
    E = lambda block: enc(ecb, block)[1][:16]

    def chain(k):
        o = C.create_string_buffer(16)
        n = C.c_ulong()
        B.BCryptGetProperty(k, W("IV"), o, 16, C.byref(n), 0)
        return o.raw

    _, k = aes_key(None)
    _, first, _ = enc(k, b"a" * 16)
    _, padded, _ = enc(k, b"q" * 16, flags=1)
    print("a padded call starts from the key's value:", padded[:16] == E(xor(b"q" * 16, first)),
          "; leaves it zero:", chain(k) == bytes(16))
    _, c, ivout = enc(k, b"p" * 20, iv=b"\x11" * 16, flags=1)
    print("padded with an IV: key value zero:", chain(k) == bytes(16), "; IV buffer = last block:", ivout == c[-16:])
    dec(k, c, iv=b"\x11" * 16, flags=1)
    print("padded decrypt leaves the key value zero:", chain(k) == bytes(16))
    got = C.c_ulong()
    print("size query, IV of 15:", st(B.BCryptEncrypt(k, b"x" * 16, 16, None, C.create_string_buffer(15), 15, None, 0, C.byref(got), 0)), got.value)
    got.value = 0
    print("size query, ECB with an IV:", st(B.BCryptEncrypt(ecb, b"x" * 16, 16, None, C.create_string_buffer(16), 16, None, 0, C.byref(got), 0)), got.value)
    alg = C.c_void_p()
    check(B.BCryptOpenAlgorithmProvider(C.byref(alg), W("AES"), None, 0))
    secret = bytes(range(1, 65))
    for n in (17, 31, 33, 40, 64):
        h = C.c_void_p()
        r = B.BCryptGenerateSymmetricKey(alg, C.byref(h), None, 0, secret, n, 0)
        bits = C.c_ulong()
        if not r:
            B.BCryptGetProperty(h, W("KeyLength"), C.byref(bits), 4, C.byref(got), 0)
        print("key of %d bytes: %s, %d bits" % (n, st(r), bits.value))
    _, k = aes_key(None)
    enc(k, b"a" * 16)
    for n in (15, 17, 16):
        print("set IV of %d bytes: %s" % (n, st(B.BCryptSetProperty(k, W("IV"), b"\x22" * n, n, 0))))
    print("the next call starts from it:", enc(k, b"a" * 16)[1][:16] == E(xor(b"a" * 16, b"\x22" * 16)))
    print("set IV on an algorithm:", st(B.BCryptSetProperty(alg, W("IV"), b"\x22" * 16, 16, 0)),
          "; on an ECB key:", st(B.BCryptSetProperty(ecb, W("IV"), b"\x22" * 16, 16, 0)))
    _, k = aes_key(None)
    _, before, _ = enc(k, b"a" * 16)
    iv = C.create_string_buffer(b"i" * 16, 16)
    B.BCryptEncrypt(k, b"", 0, None, iv, 16, C.create_string_buffer(16), 16, C.byref(got), 0)
    print("a call of no block keeps the key value:", chain(k) == before, "; and the IV buffer:", iv.raw == b"i" * 16)
    print("no block, IV of 15:", st(B.BCryptEncrypt(k, b"", 0, None, C.create_string_buffer(15), 15, C.create_string_buffer(16), 16, C.byref(got), 0)),
          "; ECB with an IV:", st(B.BCryptEncrypt(ecb, b"", 0, None, C.create_string_buffer(16), 16, C.create_string_buffer(16), 16, C.byref(got), 0)))
    buf = C.create_unicode_buffer("ChainingModeECB", 40)
    for n in (0, 10, 80):
        print("ChainingMode, cbInput %d: %s" % (n, st(B.BCryptSetProperty(alg, W("ChainingMode"), buf, n, 0))))
    tail = C.create_string_buffer("ChainingModeECBxx".encode("utf-16le"), 36)
    print("ChainingMode with characters past the name, cbInput 30:", st(B.BCryptSetProperty(alg, W("ChainingMode"), tail, 30, 0)))
    # Padded decryption into a short output: 20 bytes in 32.
    _, k = aes_key(None)
    _, msg, _ = enc(k, b"p" * 20, iv=b"\x11" * 16, flags=1)
    for cb in (15, 16, 19, 20):
        _, kk = aes_key(None)
        enc(kk, b"a" * 16)
        before = chain(kk)
        ivb = C.create_string_buffer(b"\x11" * 16, 16)
        n = C.c_ulong()
        r = B.BCryptDecrypt(kk, msg, 32, None, ivb, 16, C.create_string_buffer(32), cb, C.byref(n), 1)
        print("padded decrypt of 32 into %d: %s %d; IV buffer %s; key value %s" % (
            cb, st(r), n.value, "kept" if ivb.raw == b"\x11" * 16 else "last block" if ivb.raw == msg[16:] else "other",
            "kept" if chain(kk) == before else "zero" if chain(kk) == bytes(16) else "other"))
    _, kk = aes_key(None)
    ivb = C.create_string_buffer(16)
    r = B.BCryptDecrypt(kk, bytes(range(16)), 16, None, ivb, 16, C.create_string_buffer(16), 16, C.byref(got), 1)
    print("bad padding: %s; IV buffer = the block: %s; key value zero: %s" % (st(r), ivb.raw == bytes(range(16)), chain(kk) == bytes(16)))
    for f in (0, 1):
        for name, fn in (("encrypt", B.BCryptEncrypt), ("decrypt", B.BCryptDecrypt)):
            n = C.c_ulong(0xDEAD)
            r = fn(kk, None, 0, None, None, 0, C.create_string_buffer(16), 16, C.byref(n), f)
            n2 = C.c_ulong(0xDEAD)
            r2 = fn(kk, b"", 0, None, None, 0, C.create_string_buffer(16), 16, C.byref(n2), f)
            print("%s, padding %d, NULL input of 0: %s %d; empty input: %s %d" % (name, f, st(r), n.value, st(r2), n2.value))
    # Which comes first, a short output or a bad IV, and the size given with an IV refusal.
    _, k = aes_key(None)
    for name, fn, data, f in (("encrypt", B.BCryptEncrypt, b"x" * 32, 0), ("encrypt", B.BCryptEncrypt, b"x" * 32, 1),
                              ("decrypt", B.BCryptDecrypt, b"x" * 32, 0), ("decrypt", B.BCryptDecrypt, msg, 1)):
        for cb in (8, 64):
            n = C.c_ulong(0xDEAD)
            r = fn(k, data, 32, None, C.create_string_buffer(15), 15, C.create_string_buffer(64), cb, C.byref(n), f)
            print("%s, padding %d, IV of 15, output %d: %s %d" % (name, f, cb, st(r), n.value))
    # ECB given an IV shorter than a block: the IV's size, or ECB taking no IV.
    _, e = aes_key("ChainingModeECB")
    for name, fn, f in (("encrypt", B.BCryptEncrypt, 0), ("encrypt", B.BCryptEncrypt, 1),
                        ("decrypt", B.BCryptDecrypt, 0)):
        for cb in (8, 64):
            n = C.c_ulong(0xDEAD)
            r = fn(e, b"x" * 32, 32, None, C.create_string_buffer(15), 15, C.create_string_buffer(64), cb, C.byref(n), f)
            print("ECB %s, padding %d, IV of 15, output %d: %s %d" % (name, f, cb, st(r), n.value))
    sha = C.c_void_p()
    check(B.BCryptOpenAlgorithmProvider(C.byref(sha), W("SHA1"), None, 0))
    h = C.c_void_p()
    check(B.BCryptCreateHash(sha, C.byref(h), None, 0, None, 0, 0))
    o = C.create_string_buffer(64)
    print("hash handle HashBlockLength:", st(B.BCryptGetProperty(h, W("HashBlockLength"), o, 64, C.byref(got), 0)))
    B.BCryptFinishHash(h, o, 20, 0)
    for p in ("HashDigestLength", "AlgorithmName"):
        print("after the finish, %s: %s" % (p, st(B.BCryptGetProperty(h, W(p), o, 64, C.byref(got), 0))))


if __name__ == "__main__":
    main()
    more()
