#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""The derived vectors of src/qa/wpa_crypto_test.c, made with Python's own
hashlib and hmac, and an RC4 written here, independent of the C code under
test (design record 0036, section 5).

The published vectors the test carries (RFC 2202, RFC 6070, RFC 3394, RFC
6229 and the IEEE 802.11 PRF and passphrase vectors) are checked here too
where Python's library computes them, so that a vector typed wrong is caught
by a second implementation. The derived ones (the PTK of a 4-way handshake
and the two EAPOL-Key MICs, over a synthetic buffer) follow IEEE 802.11's definitions as wpa_supplicant
implements them (src/common/wpa_common.c, wpa_pmk_to_ptk and
wpa_eapol_key_mic): the PTK is PRF-SHA1(PMK, "Pairwise key expansion",
min(AA, SPA) || max(AA, SPA) || min(ANonce, SNonce) || max(ANonce, SNonce)),
the MIC HMAC-MD5 (descriptor version 1) or HMAC-SHA1 cut to 16 bytes
(version 2) over the frame with its MIC field zero, keyed by the KCK, the
first 16 bytes of the PTK.

    python3 src/qa/wpa_vectors.py          print every vector as C
    python3 src/qa/wpa_vectors.py --check  exit 1 if a published one differs
"""
import hashlib
import hmac
import sys


def prf_sha1(key, label, data, n):
    out = b""
    i = 0
    while len(out) < n:
        out += hmac.new(key, label + b"\x00" + data + bytes([i]), hashlib.sha1).digest()
        i += 1
    return out[:n]


def rc4(key, n):
    s = list(range(256))
    j = 0
    for i in range(256):
        j = (j + s[i] + key[i % len(key)]) & 0xFF
        s[i], s[j] = s[j], s[i]
    i = j = 0
    out = bytearray()
    for _ in range(n):
        i = (i + 1) & 0xFF
        j = (j + s[i]) & 0xFF
        s[i], s[j] = s[j], s[i]
        out.append(s[(s[i] + s[j]) & 0xFF])
    return bytes(out)


H = bytes.fromhex

# Published vectors, as the C test carries them.
PUBLISHED = [
    ("RFC 2202 HMAC-MD5 1", hmac.new(b"\x0b" * 16, b"Hi There", hashlib.md5).digest(),
     H("9294727a3638bb1c13f48ef8158bfc9d")),
    ("RFC 2202 HMAC-MD5 2", hmac.new(b"Jefe", b"what do ya want for nothing?", hashlib.md5).digest(),
     H("750c783e6ab0b503eaa86e310a5db738")),
    ("RFC 2202 HMAC-MD5 3", hmac.new(b"\xaa" * 16, b"\xdd" * 50, hashlib.md5).digest(),
     H("56be34521d144c88dbb8c733f0e8b3f6")),
    ("RFC 2202 HMAC-SHA1 1", hmac.new(b"\x0b" * 20, b"Hi There", hashlib.sha1).digest(),
     H("b617318655057264e28bc0b6fb378c8ef146be00")),
    ("RFC 2202 HMAC-SHA1 2", hmac.new(b"Jefe", b"what do ya want for nothing?", hashlib.sha1).digest(),
     H("effcdf6ae5eb2fa2d27416d5f184df9c259a7c79")),
    ("RFC 2202 HMAC-SHA1 3", hmac.new(b"\xaa" * 20, b"\xdd" * 50, hashlib.sha1).digest(),
     H("125d7342b9ac11cd91a39af48aa17b4f63f175d3")),
    ("RFC 6070 1", hashlib.pbkdf2_hmac("sha1", b"password", b"salt", 1, 20),
     H("0c60c80f961f0e71f3a9b524af6012062fe037a6")),
    ("RFC 6070 2", hashlib.pbkdf2_hmac("sha1", b"password", b"salt", 2, 20),
     H("ea6c014dc72d6f8ccd1ed92ace1d41f0d8de8957")),
    ("RFC 6070 3", hashlib.pbkdf2_hmac("sha1", b"password", b"salt", 4096, 20),
     H("4b007901b765489abead49d926f721d065a429c1")),
    ("RFC 6070 5", hashlib.pbkdf2_hmac("sha1", b"passwordPASSWORDpassword",
                                       b"saltSALTsaltSALTsaltSALTsaltSALTsalt", 4096, 25),
     H("3d2eec4fe41c849b80c8d83662c0e44a8b291a964cf2f07038")),
    ("802.11 PSK password IEEE", hashlib.pbkdf2_hmac("sha1", b"password", b"IEEE", 4096, 32),
     H("f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e")),
    ("802.11 PSK ThisIsAPassword", hashlib.pbkdf2_hmac("sha1", b"ThisIsAPassword", b"ThisIsASSID", 4096, 32),
     H("0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af")),
    ("802.11 PSK a*32 Z*32", hashlib.pbkdf2_hmac("sha1", b"a" * 32, b"Z" * 32, 4096, 32),
     H("becb93866bb8c3832cb777c2f559807c8c59afcb6eae7348850013 00a981cc62".replace(" ", ""))),
    ("802.11 PRF 0", prf_sha1(b"\x0b" * 20, b"prefix", b"Hi There", 64),
     H("bcd4c650b30b9684951829e0d75f9d54b862175ed9f00606e17d8da35402ffee"
       "75df78c3d31e0f889f012120c0862beb67753e7439ae242edb8373698356cf5a")),
    ("802.11 PRF 1", prf_sha1(b"Jefe", b"prefix", b"what do ya want for nothing?", 64),
     H("51f4de5b33f249adf81aeb713a3c20f4fe631446fabdfa58244759ae58ef9009"
       "a99abf4eac2ca5fa87e692c440eb40023e7babb206d61de7b92f41529092b8fc")),
    ("802.11 PRF 2", prf_sha1(b"\xaa" * 20, b"prefix", b"\xdd" * 50, 64),
     H("e1ac546ec4cb636f9976487be5c86be17a0252ca5d8d8df12cfb0473525249ce"
       "9dd8d177ead710bc9b5905472391 07aef7b4abd43d87f0a68f1cbd9e2b6f7607".replace(" ", ""))),
    ("RFC 6229 RC4 40-bit offset 0", rc4(H("0102030405"), 16),
     H("b2396305f03dc027ccc3524a0a1118a8")),
]

# The derived 4-way handshake: the PMK of the passphrase vector above, two
# addresses and two nonces of this test's own choosing.
PMK = H("f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e")
AA = H("020000000001")
SPA = H("020000000002")
ANONCE = bytes(range(0x10, 0x30))
SNONCE = bytes(range(0x80, 0xA0))


def ptk(n):
    data = min(AA, SPA) + max(AA, SPA) + min(ANONCE, SNONCE) + max(ANONCE, SNONCE)
    return prf_sha1(PMK, b"Pairwise key expansion", data, n)


# A synthetic buffer of 99 bytes with the EAPOL-Key MIC position zeroed, as
# the C test builds it: byte i is i & 0xFF but bytes 81 to 96, where an
# EAPOL-Key frame's MIC field is (the 4-byte EAPOL header, then the key
# descriptor, whose MIC field begins at its byte 77). It is not a valid frame;
# the MIC is computed over it as over one.
FRAME = bytearray(i & 0xFF for i in range(99))
FRAME[81:97] = b"\x00" * 16
FRAME = bytes(FRAME)

DERIVED = [
    ("PTK TKIP (64)", ptk(64)),
    ("PTK CCMP (48)", ptk(48)),
    ("MIC v1 HMAC-MD5", hmac.new(ptk(64)[:16], FRAME, hashlib.md5).digest()),
    ("MIC v2 HMAC-SHA1-128", hmac.new(ptk(48)[:16], FRAME, hashlib.sha1).digest()[:16]),
    ("RC4 skip 256", rc4(H("0102030405"), 256 + 16)[256:]),
]


def as_c(name, b):
    body = ", ".join("0x%02x" % x for x in b)
    return "/* %s */ { %s }" % (name, body)


def main():
    bad = 0
    for name, got, want in PUBLISHED:
        if got != want:
            print("MISMATCH", name, got.hex(), want.hex())
            bad += 1
    if "--check" in sys.argv:
        print("%d published vectors, %d mismatched" % (len(PUBLISHED), bad))
        return 1 if bad else 0
    for name, b in DERIVED:
        print(as_c(name, b))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
