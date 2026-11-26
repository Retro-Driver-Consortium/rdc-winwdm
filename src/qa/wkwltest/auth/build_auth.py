#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the host radio against the verified, unmodified release archive."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import uuid

ARCHIVE_SHA256 = "912ea06f74e30a8e36fbb68064d6cdff218d8d591db0fc5d75dee6c81ac7fc0a"
SOURCES = """
ap/wpa_auth.c ap/wpa_auth_ie.c ap/pmksa_cache_auth.c
common/wpa_common.c common/ieee802_11_common.c
crypto/sha1.c crypto/sha1-internal.c crypto/sha1-pbkdf2.c crypto/sha1-prf.c
crypto/md5.c crypto/md5-internal.c crypto/rc4.c
crypto/aes-internal.c crypto/aes-internal-enc.c crypto/aes-internal-dec.c
crypto/aes-wrap.c crypto/aes-unwrap.c crypto/aes-omac1.c
crypto/sha256.c crypto/sha256-internal.c crypto/sha256-prf.c
utils/common.c utils/wpa_debug.c utils/wpabuf.c
""".split()
DEFINES = ["CONFIG_CRYPTO_INTERNAL", "INTERNAL_SHA1", "INTERNAL_MD5", "INTERNAL_AES",
           "CONFIG_SHA256", "CONFIG_SAE", "CONFIG_TESTING_OPTIONS",
           "CONFIG_NO_RANDOM_POOL", "CONFIG_NO_RADIUS",
           "CONFIG_NO_VLAN", "CONFIG_NO_ACCOUNTING"]


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def find_cc():
    found = shutil.which("x86_64-w64-mingw32-gcc")
    if found:
        return found
    folders = [Path(p) for p in os.environ.get("WKWL_MINGW", "").split(os.pathsep) if p]
    for folder in folders:
        for suffix in ("gcc.exe", "bin/gcc.exe", "mingw64/bin/gcc.exe", "ucrt64/bin/gcc.exe"):
            candidate = folder / suffix
            if candidate.is_file():
                return str(candidate)
    raise RuntimeError("MinGW GCC not found; use --cc or WKWL_MINGW")


def build(args):
    archive = Path(args.archive).resolve()
    if digest(archive) != ARCHIVE_SHA256:
        raise RuntimeError("archive SHA-256 mismatch")
    work = Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    # Always extract afresh: an old or edited extraction must not affect a build.
    temp = work / ("wkwlauth-" + uuid.uuid4().hex)
    temp.mkdir()
    try:
        with tarfile.open(archive, "r:gz") as tar:
            root = Path(temp).resolve()
            for member in tar.getmembers():
                target = (root / member.name).resolve()
                if not target.is_relative_to(root) or not (member.isdir() or member.isfile()):
                    raise RuntimeError("unsafe archive member: " + member.name)
            tar.extractall(root)
        src = root / "wpa_supplicant-2.11/src"
        cc = args.cc or find_cc()
        compiler = shutil.which(cc) or cc
        os.environ["PATH"] = str(Path(compiler).resolve().parent) + os.pathsep + os.environ.get("PATH", "")
        target = subprocess.check_output([cc, "-dumpmachine"], text=True).strip()
        windows = "mingw" in target
        sources = SOURCES + ["utils/os_win32.c" if windows else "utils/os_unix.c"]
        defines = DEFINES + (["CONFIG_NATIVE_WINDOWS"] if windows else [])
        if windows:
            # The testing-only MIC corruption hook uses POSIX drand48().
            # Its probability stays zero; this is unrelated to key entropy,
            # which os_win32.c obtains from CryptGenRandom.
            defines.append("drand48()=((double)rand()/((double)RAND_MAX+1.0))")
        out = Path(args.out).resolve()
        out.parent.mkdir(parents=True, exist_ok=True)
        print("defines: " + " ".join(defines), flush=True)
        for name in sources:
            print(name + " SHA-256 " + digest(src / name), flush=True)
        cmd = [cc, "-std=gnu99", "-O2", "-static", "-ffunction-sections", "-fdata-sections",
               "-Wl,--gc-sections", "-isystem", str(src), "-isystem", str(src / "utils")]
        cmd += ["-D" + d for d in defines]
        glue = Path(__file__).with_name("wkwlauth.c")
        # Enforce the repository's warnings for its glue, independently of upstream.
        obj = root / "wkwlauth.o"
        subprocess.run(cmd + ["-Wall", "-Wextra", "-Werror", "-c", str(glue), "-o", str(obj)], check=True)
        subprocess.run(cmd + [str(obj)] + [str(src / s) for s in sources] +
                       ["-o", str(out)] + (["-lws2_32", "-ladvapi32"] if windows else []), check=True)
        print(str(out.name) + " SHA-256 " + digest(out), flush=True)
    finally:
        if not temp.resolve().is_relative_to(work):
            raise RuntimeError("extraction directory escaped --work")
        shutil.rmtree(temp)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True)
    parser.add_argument("--work", required=True)
    parser.add_argument("--cc")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    try:
        build(args)
    except (OSError, RuntimeError, subprocess.CalledProcessError, tarfile.TarError) as error:
        parser.exit(2, "build_auth: " + str(error) + "\n")


if __name__ == "__main__":
    main()
