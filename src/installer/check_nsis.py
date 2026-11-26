"""Compile the desktop and standalone WPA installers and read what they pack
(docs/roadmap.md, task 7.4; docs/testing/installer-compile-check.md).

    python3 installer/check_nsis.py [--makensis PATH] [--build DIR]
                                    [--scratch DIR] [--keep] [--dummy]

makensis on Windows refuses the script's forward-slash File paths
(question 239's decision (a)); on Linux it reads them, and the Linux build is
the one README.md runs. So on Windows this check compiles a scratch copy of
installer/desktop.nsi whose quoted "../" paths are rewritten to backslashes,
and it fails if the tracked script itself has a backslash there, since the
Linux build must keep reading it. The scratch tree links the build folder and
src/resources and src/ndis, so every file packed is the one the build made.
It is always a uniquely named folder the check makes: with --scratch, a child
of that folder, so files the caller keeps there are never removed; --keep
leaves the child for reading.

The standalone WPA setup is built first, followed by the desktop installer
plain, with WITH_NDIS, and with both WITH_NDIS and WITH_WPA. --dummy creates
stand-in inputs in the scratch child, including WKWPA.EXE, WKWPASVC.EXE and
WPADET.EXE. These are not programs or release images. The standalone setup
then replaces its stand-in before the desktop build packs it.

Each output installer is read back: its zlib blocks are inflated and each
File line of the compiler's -V4 log is held to the built file of that name,
size and SHA-256. Any file packed from something other than the build, and a
compile that fails, is a failure; the exit is 1.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
BUILDS = (("wpa-setup", (), "wpasetup.nsi"),
          ("plain", (), "desktop.nsi"),
          ("ndis", ("-DWITH_NDIS",), "desktop.nsi"),
          ("wpa", ("-DWITH_NDIS", "-DWITH_WPA"), "desktop.nsi"))
PREFIX = "winwdm-nsis-"
SIGNATURE = b"NullsoftInst"
FILE_LINE = re.compile(r'^File: "([^"]+)"(?:->"([^"]*)")? \[compress\] (\d+)(?:/(\d+))?\s+bytes',
                       re.MULTILINE)
PATH = re.compile(r'"(\.\./[^"]*)"')


def fail(message):
    print("check_nsis: " + message)
    raise SystemExit(1)


def link(src, dst):
    if os.name == "nt":
        # cmd reads & ^ and % in an unquoted path as its own syntax: quote
        # both paths, and refuse the two characters quoting does not cover.
        for path in (src, dst):
            if '"' in path or "%" in path:
                fail("cannot link %s to %s: a path holds a quote or a percent sign" % (dst, src))
        p = subprocess.run('cmd /d /v:off /s /c "mklink /J "%s" "%s""'
                           % (os.path.normpath(dst), os.path.normpath(src)),
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if p.returncode:
            fail("cannot link %s to %s: %s" % (dst, src, p.stdout.decode("latin-1").strip()))
    else:
        os.symlink(src, dst)


def make_scratch(parent=None):
    """A folder this check makes and so may remove: a uniquely named child,
    never the --scratch folder itself, which holds files of the caller's."""
    return tempfile.mkdtemp(prefix=PREFIX, dir=parent)


def cleanup(scratch):
    """Remove the links first: a folder removed with a junction still in it
    could take the build it points at with it."""
    if not os.path.basename(os.path.normpath(scratch)).startswith(PREFIX):
        raise ValueError("not a folder this check made: %s" % scratch)
    for name in ("build", "resources", "ndis"):
        path = os.path.join(scratch, name)
        try:
            if os.path.islink(path):
                os.unlink(path)
            elif os.name == "nt" and os.path.isdir(path):
                os.rmdir(path)
        except OSError:
            pass
    shutil.rmtree(scratch, ignore_errors=True)


def prepare(scratch, build):
    installer = os.path.join(scratch, "installer")
    os.makedirs(installer)
    for script in ("desktop.nsi", "wpasetup.nsi"):
        text = open(os.path.join(HERE, script), "rb").read().decode("latin-1")
        if re.search(r'"\.\.\\', text):
            fail("tracked installer/%s has a backslash in a quoted relative path" % script)
        if os.name == "nt":
            text = PATH.sub(lambda m: '"' + m.group(1).replace("/", "\\") + '"', text)
        with open(os.path.join(installer, script), "wb") as f:
            f.write(text.encode("latin-1"))
    link(build, os.path.join(scratch, "build"))
    link(os.path.join(SRC, "resources"), os.path.join(scratch, "resources"))
    link(os.path.join(SRC, "ndis"), os.path.join(scratch, "ndis"))
    os.makedirs(os.path.join(build, "DESKTOP", "WPA"), exist_ok=True)


def compile(makensis, scratch, defines, script):
    cmd = [makensis, "-V4"] + list(defines)
    cmd.append(os.path.join("installer", script))
    try:
        p = subprocess.run(cmd, cwd=scratch, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except FileNotFoundError:
        return 127, "makensis is not installed or not on PATH"
    return p.returncode, p.stdout.decode("latin-1")


def blocks(path):
    """The installer's data blocks, in the order it holds them: a block whose
    size word has the high bit set is deflated, one without is stored."""
    data = open(path, "rb").read()
    i = data.find(SIGNATURE)
    if i < 0 or i < 4 or data[i - 4:i] != b"\xef\xbe\xad\xde":
        fail("%s is not an NSIS installer this check can read" % path)
    off = i + 12 + 8            # signature, two dwords, then the first block header
    out = []
    while off + 4 <= len(data):
        hdr = struct.unpack_from("<I", data, off)[0]
        size = hdr & 0x7FFFFFFF
        if size == 0 or off + 4 + size > len(data):
            break
        if hdr & 0x80000000:
            d = zlib.decompressobj(-15)
            try:
                raw = d.decompress(data[off + 4:off + 4 + size], 8000000)
            except zlib.error:
                fail("%s: a data block at %d does not inflate" % (path, off))
            if not d.eof:
                fail("%s: a data block at %d is cut short" % (path, off))
        else:
            raw = data[off + 4:off + 4 + size]
        out.append(raw)
        off += 4 + size
    return out


def inputs(roots):
    """Every file of the input roots, by lower-case name and size."""
    found = {}
    for root in roots:
        for folder, _, names in os.walk(root):
            for name in names:
                path = os.path.join(folder, name)
                try:
                    size = os.path.getsize(path)
                except OSError:
                    continue
                found.setdefault((name.lower(), size), []).append(path)
    return found


def digest(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def check(makensis, build, scratch):
    prepare(scratch, build)
    roots = [build, os.path.join(SRC, "resources"), os.path.join(SRC, "ndis")]
    index = inputs(roots)
    hashes = {}
    faults = 0
    for label, defines, script in BUILDS:
        flags = "".join(" " + d for d in defines)
        exit_code, log = compile(makensis, scratch, defines, script)
        with open(os.path.join(scratch, label + ".log"), "wb") as f:
            f.write(log.encode("latin-1"))
        print("%s: makensis -V4%s installer/%s exit %d" % (label, flags, script, exit_code))
        if exit_code:
            print(log[-2000:])
            faults += 1
            continue
        if "Using zlib compression." not in log:
            print("  not zlib: this check reads zlib blocks only")
            faults += 1
            continue
        if "Using bzip2" in log or "Using lzma" in log:
            print("  not zlib: this check reads zlib blocks only")
            faults += 1
            continue
        index = inputs(roots)
        hashes = {}
        out = os.path.join(build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
        if not os.path.isfile(out):
            print("  no SETUP.EXE at %s" % out)
            faults += 1
            continue
        saved = os.path.join(scratch, "SETUP-%s.EXE" % label)
        shutil.copyfile(out, saved)
        lines = []
        for m in re.finditer(r"^Install: (.*)$", log, re.MULTILINE):
            lines.append(m.group(1))
        print("  SETUP.EXE %d bytes; %s" % (os.path.getsize(saved),
                                            " ".join(lines) or "no summary"))
        # NSIS 3.x logs a stored file as "N bytes" and a compressed one as
        # "N/M bytes"; either way the uncompressed size is the last number,
        # which a stored file's line names once.
        files = [(src, oname, int(compressed), int(usize or compressed))
                 for src, oname, compressed, usize in FILE_LINE.findall(log)]
        if not files:
            print("  the compiler packed no File: the script names none")
            faults += 1
            continue
        data = blocks(saved)
        # The first File line's block: the first one that holds its built file.
        start = None
        first_name, first_size = os.path.basename(files[0][0]).lower(), int(files[0][3])
        for i, block in enumerate(data):
            if len(block) != first_size:
                continue
            h = hashlib.sha256(block).hexdigest()
            for path in index.get((first_name, first_size), []):
                if hashes.setdefault(path, digest(path)) == h:
                    start = i
                    break
            if start is not None:
                break
        if start is None:
            print("  no data block holds %s: the installer packs nothing this build made"
                  % files[0][0])
            faults += 1
            continue
        print("  %d %s before the first File block" % (start, "block" if start == 1 else "blocks"))
        at = start
        matched = 0
        packed = {}
        for src, oname, compressed, usize in files:
            src, usize = os.path.basename(src), int(usize)
            name = oname or src
            key = (src.lower(), usize)
            if int(compressed) == 0:
                # NSIS keeps one copy of a file packed twice; the second line
                # names the first one's data.
                if key not in packed:
                    print("  FAIL %s: no earlier copy packed" % src)
                    faults += 1
                else:
                    print("  %-24s -> %-12s %8d  same data as the first copy" % (src, name, usize))
                    matched += 1
                continue
            if at >= len(data):
                print("  FAIL %s: no data block left" % src)
                faults += 1
                continue
            block = data[at]
            at += 1
            if len(block) != usize:
                print("  FAIL %-24s %8d bytes, block holds %d" % (src, usize, len(block)))
                faults += 1
                continue
            h = hashlib.sha256(block).hexdigest()
            hit = None
            for path in index.get(key, []):
                if hashes.setdefault(path, digest(path)) == h:
                    hit = path
                    break
            if hit is None:
                print("  FAIL %-24s %8d bytes %s: not a built file" % (src, usize, h[:16]))
                faults += 1
                continue
            packed[key] = h
            matched += 1
            print("  %-24s -> %-12s %8d  %s" % (src, name, usize, h))
        tail = len(data) - at
        if tail == 0:
            print("  no data block after the last File: the uninstaller is missing")
            faults += 1
        else:
            print("  %d data block%s after the last File: the uninstaller"
                  % (tail, "" if tail == 1 else "s"))
        print("  %d files, %d matched the build" % (len(files), matched))
    if faults:
        print("check_nsis: %d fault(s)" % faults)
        return 1
    print("check_nsis: passed")
    return 0


def dummy_inputs(build):
    """Stand-ins for absent programs and drivers; never claim a release build."""
    names = set()
    for script in ("desktop.nsi", "wpasetup.nsi"):
        text = open(os.path.join(HERE, script), encoding="ascii").read()
        names.update(re.findall(r'"\.\./build/([^"$]+)"', text))
    for folder, ext in (("NT3", "SYS"), ("WIN3", "386")):
        names.update(folder + "/" + stem + "." + ext
                     for stem in ("WINWDM", "W100", "W105", "W110", "W120", "W130"))
    for name in sorted(names):
        path = os.path.join(build, *name.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(("dummy input " + name).encode("ascii"))


def main(argv):
    makensis = "makensis"
    build = os.path.join(SRC, "build")
    scratch = None
    keep = False
    dummy = False
    args = argv[1:]
    while args:
        a = args.pop(0)
        if a == "--makensis" and args:
            makensis = args.pop(0)
        elif a == "--build" and args:
            build = args.pop(0)
        elif a == "--scratch" and args:
            scratch = args.pop(0)
        elif a == "--dummy":
            dummy = True
        elif a == "--keep":
            keep = True
        else:
            print("usage: python3 installer/check_nsis.py [--makensis PATH] [--build DIR] "
                  "[--scratch DIR] [--keep] [--dummy]")
            return 2
    build = os.path.abspath(build)
    if not dummy and not os.path.isdir(build):
        fail("no build folder at %s: build the images first (README.md, Build on Linux)" % build)
    parent = None
    if scratch:
        parent = os.path.abspath(scratch)
        os.makedirs(parent, exist_ok=True)
    scratch = make_scratch(parent)
    try:
        if dummy:
            build = os.path.join(scratch, "dummy")
            dummy_inputs(build)
        return check(makensis, build, scratch)
    finally:
        if not keep:
            cleanup(scratch)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
