#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Altered copies of the supplicant's crypto, each shown to fail
src/qa/wpa_crypto_test.c (design record 0036, section 5).

Each copy changes one rule of one of wpa_supplicant 2.12's crypto files
(src/wpa/upstream/src/crypto) in a copy of that folder outside the tree and
builds the test against it; the unaltered files are built first and must
pass. A copy the test does not fail is a survivor, and the run fails. Run it
where the test builds, a Linux build host with GCC:

    python3 src/qa/wpa_crypto_alter.py [--cc gcc] [name ...]

With names, only those copies are run.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
UP = os.path.join(SRC, "wpa", "upstream", "src")

# (name, what it alters, file under crypto/, text, its replacement); each text occurs once.
COPIES = [
    ("sha1-init", "SHA-1's first state word changed", "sha1-internal.c",
     "context->state[0] = 0x67452301;", "context->state[0] = 0x67452300;"),
    ("hmac-sha1-ipad", "HMAC-SHA1's inner pad byte changed", "sha1.c",
     "k_pad[i] ^= 0x36;", "k_pad[i] ^= 0x35;"),
    ("hmac-sha1-opad", "HMAC-SHA1's outer pad byte changed", "sha1.c",
     "k_pad[i] ^= 0x5c;", "k_pad[i] ^= 0x5d;"),
    ("md5-round1", "MD5's first round constant changed", "md5-internal.c",
     "in[0] + 0xd76aa478, 7);", "in[0] + 0xd76aa479, 7);"),
    ("hmac-md5-ipad", "HMAC-MD5's inner pad byte changed", "md5.c",
     "k_pad[i] ^= 0x36;", "k_pad[i] ^= 0x37;"),
    ("pbkdf2-one-round-short", "PBKDF2 runs one iteration fewer", "sha1-pbkdf2.c",
     "for (i = 1; i < iterations; i++) {", "for (i = 2; i < iterations; i++) {"),
    ("prf-counter", "the 802.11 PRF's counter starts at 1", "sha1-prf.c",
     "u8 counter = 0;", "u8 counter = 1;"),
    ("rc4-skip-short", "RC4 skips one byte fewer", "rc4.c",
     "for (k = 0; k < skip; k++) {", "for (k = 1; k < skip; k++) {"),
    ("unwrap-no-integrity", "AES key unwrap no longer checks its integrity value", "aes-unwrap.c",
     "if (a[i] != 0xa6)", "if (a[i] != 0xa6 && 0)"),
    ("aes-rcon", "AES key expansion's first round constant changed (the small tables aes_i.h selects)", "aes-internal.c",
     "0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1B, 0x36", "0x03, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1B, 0x36"),
    ("aes-td0", "an AES decryption table word changed", "aes-internal.c",
     "0x51f4a750U, 0x7e416553U,", "0x51f4a751U, 0x7e416553U,"),
]

CRYPTO = ["sha1.c", "sha1-internal.c", "sha1-pbkdf2.c", "sha1-prf.c", "md5.c", "md5-internal.c",
          "rc4.c", "aes-internal.c", "aes-internal-dec.c", "aes-unwrap.c"]
UTILS = ["common.c", "wpa_debug.c", "os_unix.c"]
DEFS = ["-DCONFIG_CRYPTO_INTERNAL", "-DINTERNAL_SHA1", "-DINTERNAL_MD5", "-DINTERNAL_AES"]


def build_and_run(cc, up, work):
    exe = os.path.join(work, "t")
    cmd = [cc] + DEFS + ["-I" + up, "-I" + os.path.join(up, "utils"), "-std=gnu99", "-O2", "-w",
                         os.path.join(HERE, "wpa_crypto_test.c")]
    cmd += [os.path.join(up, "crypto", f) for f in CRYPTO]
    cmd += [os.path.join(up, "utils", f) for f in UTILS]
    cmd += ["-o", exe]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        return None, r.stderr
    r = subprocess.run([exe], capture_output=True, text=True)
    return r.returncode, r.stdout


def main(argv):
    cc = "gcc"
    names = []
    i = 0
    while i < len(argv):
        if argv[i] == "--cc":
            cc = argv[i + 1]
            i += 2
            continue
        names.append(argv[i])
        i += 1
    with tempfile.TemporaryDirectory() as work:
        rc, out = build_and_run(cc, UP, work)
        if rc != 0:
            print("the unaltered files do not pass:\n" + str(out))
            return 1
        survivors = 0
        run = 0
        for name, what, f, text, repl in COPIES:
            if names and name not in names:
                continue
            copy = os.path.join(work, "up")
            if os.path.exists(copy):
                shutil.rmtree(copy)
            shutil.copytree(UP, copy)
            path = os.path.join(copy, "crypto", f)
            s = open(path, "rb").read().decode("ascii")
            if s.count(text) != 1:
                print("%s: the text to alter is not in %s once" % (name, f))
                return 1
            open(path, "wb").write(s.replace(text, repl).encode("ascii"))
            rc, out = build_and_run(cc, copy, work)
            run += 1
            if rc is None:
                print("%s: does not build: %s" % (name, out))
                return 1
            if rc == 0:
                survivors += 1
                print("SURVIVED %s (%s)" % (name, what))
            else:
                print("caught %s (%s)" % (name, what))
        print("wpa_crypto_alter: %d altered copies, %d caught, %d survived" % (run, run - survivors, survivors))
        return 1 if survivors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
