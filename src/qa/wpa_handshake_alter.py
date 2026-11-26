#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Altered copies of the supplicant's state machine, each shown to fail
src/qa/wpa_handshake_test.c (design record 0036, step 7).

Each copy changes one rule of src/rsn_supp/wpa.c (as it arrived in
src/wpa/upstream) in a copy of that tree outside the working tree and builds
the handshake test against it; the unaltered files are built first and must
pass. A copy the test does not fail is a survivor, and the run fails. Run it
where the test builds, a Linux build host with GCC:

    python3 src/qa/wpa_handshake_alter.py [--cc gcc] [name ...]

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

# (name, what it alters, file under src/, text, its replacement); each text
# occurs once in the file. The MIC copy keeps the initial TPTK validation
# and promotion, then bypasses validation of an established PTK's frames.
COPIES = [
    ("m3-replay-counter", "the supplicant's message 3 replay counter check removed",
     "rsn_supp/wpa.c",
     "if (sm->rx_replay_counter_set &&", "if (0 &&"),
    ("ptk-reinstall-guard", "the key reinstallation guard removed",
     "rsn_supp/wpa.c",
     "if (sm->ptk.installed ||", "if (0 ||"),
    ("m3-mic", "the MIC check of message 3 removed",
     "rsn_supp/wpa.c",
     "int ok = 0;",
     "int ok = 0; if (sm->ptk_set && !sm->tptk_set) return 0;"),
    ("gtk-install-skip", "the GTK install skipped",
     "rsn_supp/wpa.c",
     "const u8 *_gtk = gd->gtk;", "const u8 *_gtk = gd->gtk; return 0;"),
    ("gtk-reinstall-guard", "the GTK reinstallation guard removed",
     "rsn_supp/wpa.c",
     "if ((sm->gtk.gtk_len == (size_t) gd->gtk_len &&",
     "if (0 && (sm->gtk.gtk_len == (size_t) gd->gtk_len &&"),
    ("m4-again-mic", "the MIC of the message 4 answering a repeated message 3 corrupted",
     "rsn_supp/wpa.c",
     "size_t kde_len = 0, extra_len = 0;",
     "size_t kde_len = 0, extra_len = 0; if (ptk->installed) ptk->kck[0] ^= 1;"),
]

SOURCES = [
    "ap/wpa_auth.c", "ap/wpa_auth_ie.c",
    "rsn_supp/wpa.c", "rsn_supp/wpa_ie.c", "rsn_supp/pmksa_cache.c",
    "common/wpa_common.c", "common/ieee802_11_common.c",
    "crypto/sha1.c", "crypto/sha1-internal.c", "crypto/sha1-pbkdf2.c",
    "crypto/sha1-prf.c", "crypto/md5.c", "crypto/md5-internal.c",
    "crypto/rc4.c", "crypto/aes-internal.c", "crypto/aes-internal-dec.c",
    "crypto/aes-unwrap.c", "crypto/aes-omac1.c", "crypto/aes-wrap.c",
    "crypto/aes-internal-enc.c", "crypto/sha256.c",
    "crypto/sha256-internal.c", "crypto/sha256-prf.c",
    "utils/common.c", "utils/wpa_debug.c", "utils/os_unix.c", "utils/wpabuf.c",
]
DEFS = ["-DCONFIG_CRYPTO_INTERNAL", "-DINTERNAL_SHA1", "-DINTERNAL_MD5",
        "-DINTERNAL_AES", "-DCONFIG_TESTING_OPTIONS"]


def build_and_run(cc, up, work):
    exe = os.path.join(work, "t")
    cmd = [cc] + DEFS + ["-I" + HERE, "-I" + up,
                         "-I" + os.path.join(up, "utils"),
                         "-std=gnu99", "-O2", "-w",
                         os.path.join(HERE, "wpa_handshake_test.c"),
                         os.path.join(HERE, "wpa_auth_glue.c")]
    cmd += [os.path.join(up, f) for f in SOURCES]
    cmd += ["-o", exe]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        return None, r.stderr
    r = subprocess.run([exe], cwd=SRC, capture_output=True, text=True,
                       timeout=60)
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
            path = os.path.join(copy, f.replace("/", os.sep))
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
        print("wpa_handshake_alter: %d altered copies, %d caught, %d survived"
              % (run, run - survivors, survivors))
        return 1 if survivors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
