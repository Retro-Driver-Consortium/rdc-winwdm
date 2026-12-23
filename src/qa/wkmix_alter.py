"""Run the mixer core's host test against altered copies of the code it guards.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

Each alteration undoes one rule of design record 0181, sections 4.3 and
4.4, in mmdrv/wkmix.c, and must fail qa/wkmix_test.c in the check that
guards that rule. The test is built as make check builds it (src/mk/gui.mk):
with the host's own types, and with the Win16 build's types and a 16-bit
int ("int16"). An alteration named for the int16 build only must also pass
the host build, so that it is the 16-bit build that catches it. The
unaltered source passes both; an altered copy that does not compile fails
the suite.

The 16-bit build holds an int in 16 bits but the host still promotes to
its own 32-bit int, so the core is also held to types of spelled-out width
(widths below): no int, and no unsigned or signed without char, short or
long, so that defining int as short reaches every value it holds.

    python3 -I -B qa/wkmix_alter.py selftest
"""

import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CORE = "mmdrv/wkmix.c"

# (label, check that must fail, build: "both" or "int16", old, new)
ALTERATIONS = (
    ("a taper point off by two", "taper table", "both",
     "63791UL,\n    65536UL", "63793UL,\n    65536UL"),
    ("full level not exactly unity", "taper ends", "both",
     "    if (level == 0xffffU) return WK_MIX_UNITY;\n", ""),
    ("level 0 not silent", "taper ends", "both",
     "    if (level == 0) return 0;\n", ""),
    ("the taper's interpolation not rounded", "taper interpolation", "both",
     "* f + 128UL) >> 8);", "* f) >> 8);"),
    ("the taper interpolated across two points", "taper interpolation", "both",
     "    low = WkMixTaperTable[i];", "    low = WkMixTaperTable[i ? i - 1 : 0];"),
    ("unity not exact in the product", "mul edges", "both",
     "    if (a == WK_MIX_UNITY) return b;\n    if (b == WK_MIX_UNITY) return a;\n", ""),
    ("the product not rounded", "mul edges", "both",
     "    return (a * b + 32768UL) >> 16;", "    return (a * b) >> 16;"),
    ("the product held in an unsigned int", "mul edges", "int16",
     "    return (a * b + 32768UL) >> 16;",
     "    unsigned int p = (unsigned int)(a * b + 32768UL);\n    return (WK_MIX_U32)p >> 16;"),
    ("the scaled sample held in an int", "rounding", "int16",
     "    WK_MIX_S32 t;\n    if (g >= WK_MIX_UNITY) return s;\n    t = s * (WK_MIX_S32)g + 32768L;\n"
     "    if (t >= 0) return (WK_MIX_S32)((WK_MIX_U32)t >> 16);\n"
     "    return -(WK_MIX_S32)(((WK_MIX_U32)-t + 65535UL) >> 16);",
     "    int t;\n    if (g >= WK_MIX_UNITY) return s;\n    t = (int)(s * (WK_MIX_S32)g + 32768L);\n"
     "    if (t >= 0) return (WK_MIX_S32)((WK_MIX_U32)t >> 16);\n"
     "    return -(WK_MIX_S32)(((WK_MIX_U32)-(WK_MIX_S32)t + 65535UL) >> 16);"),
    ("a stream's right gain from the left words", "gain", "both",
     "    gain->Right = channelGain(master >> 16, wave >> 16, stream >> 16);",
     "    gain->Right = channelGain(master & 0xffffUL, wave & 0xffffUL, stream >> 16);"),
    ("the stream level left out", "gain", "both",
     "                    WkMixTaper((unsigned short)stream));",
     "                    WkMixTaper((unsigned short)(stream | 0xffffUL)));"),
    ("mute ignored", "mute", "both",
     "    if (mutes) {", "    if (mutes & 0x80000000UL) {"),
    ("negative samples rounded toward zero", "rounding", "both",
     "    return -(WK_MIX_S32)(((WK_MIX_U32)-t + 65535UL) >> 16);",
     "    return -(WK_MIX_S32)(((WK_MIX_U32)-t) >> 16);"),
    ("no half added before the shift", "rounding", "both",
     "    t = s * (WK_MIX_S32)g + 32768L;", "    t = s * (WK_MIX_S32)g;"),
    ("mono scaled with the right gain", "scale formats", "both",
     "    g[0] = gain->Left;", "    g[0] = channels == 2 ? gain->Left : gain->Right;"),
    ("a packet at unity scaled anyway", "unity", "both",
     "    if (g[0] >= WK_MIX_UNITY && g[1] >= WK_MIX_UNITY) return;\n", ""),
    ("a packet left alone when one channel is at unity", "scale formats", "both",
     "    if (g[0] >= WK_MIX_UNITY && g[1] >= WK_MIX_UNITY) return;",
     "    if (g[0] >= WK_MIX_UNITY || g[1] >= WK_MIX_UNITY) return;"),
    ("an 8-bit sample widened off centre", "scale formats", "both",
     "    return ((WK_MIX_S32)*p - 128L) * 256L;", "    return ((WK_MIX_S32)*p - 127L) * 256L;"),
    ("a partial frame scaled", "partial frame", "both",
     "    for (frames = bytes / frame; frames; --frames) {",
     "    for (frames = (bytes + frame - 1) / frame; frames; --frames) {"),
    ("any sample size accepted", "partial frame", "both",
     "    if ((bits != 8 && bits != 16) || (channels != 1 && channels != 2)) return 0;",
     "    if ((bits != 8 && bits != 16 && bits != 24) || (channels != 1 && channels != 2)) return 0;"),
    ("a client with one silent channel left out", "silent client", "both",
     "    if (!l && !r) return;", "    if (!l || !r) return;"),
    ("no saturation", "saturation", "both",
     "    if (v > 32767L) return 32767L;\n    if (v < -32768L) return -32768L;\n", ""),
    ("mono folded with a floor", "out formats", "both",
     "            l = (l + r) / 2L;", "            l = (l + r) >> 1;"),
    ("an 8-bit output not offset", "out formats", "both",
     "    return (unsigned char)(((WK_MIX_U32)(v + 32768L) >> 8) & 0xffUL);",
     "    return (unsigned char)(((WK_MIX_U32)v >> 8) & 0xffUL);"),
    ("the output's length not counted", "out formats", "both",
     "    return count * frame;", "    return count * 4UL;"),
)

# (label, old, new): an alteration the width rule must reject.
WIDTHS = (
    ("a bare unsigned counter", "        WK_MIX_U32 c;\n", "        unsigned c;\n"),
    ("a signed int", "    WK_MIX_S32 t;\n    if (g >= WK_MIX_UNITY) return s;", "    signed t;\n    if (g >= WK_MIX_UNITY) return s;"),
)
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
BARE = re.compile(r"\bint\b|\b(?:un)?signed\b(?!\s+(?:char|short|long)\b)")


def widths(source):
    """The lines of source that hold a value in a type of unstated width."""
    code = COMMENT.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), source)
    return [code.count("\n", 0, m.start()) + 1 for m in BARE.finditer(code)]


FLAGS = ["-std=c99", "-Wall", "-Wextra", "-Werror", "-O2"]
BUILDS = {
    "host": ([], []),
    # As src/mk/gui.mk builds wkmix16_test: the core with a 16-bit int.
    "int16": (["-m32", "-DWK_MIX_LONG_TYPES", "-Dint=short"], ["-m32", "-DWK_MIX_LONG_TYPES", "-DWK_MIX_TEST_INT16"]),
}


def changed(source, old, new):
    old = old.replace("\n", "\r\n") if "\r\n" in source else old
    new = new.replace("\n", "\r\n") if "\r\n" in source else new
    if source.count(old) != 1:
        raise AssertionError("the alteration's text is not found once: %r" % old)
    return source.replace(old, new)


def compile_c(cc, args, what):
    run = subprocess.run(cc + args, text=True, capture_output=True)
    if run.returncode:
        raise AssertionError("%s does not compile: %s" % (what, run.stderr[-2000:]))


def prepare(cc, root):
    """The test and wavepcm.c compiled once for each build."""
    objects = {}
    for build, (_, test_flags) in BUILDS.items():
        objs = []
        for name in ("qa/wkmix_test.c", "mmdrv/wavepcm.c"):
            obj = root / ("%s-%s.o" % (build, Path(name).stem))
            compile_c(cc, FLAGS + test_flags + ["-c", str(SRC / name), "-o", str(obj)], name)
            objs.append(str(obj))
        objects[build] = objs
    return objects


def run_build(cc, root, objects, build, source):
    """wkmix_test of one build over source as mmdrv/wkmix.c: (exit code, stderr)."""
    core_flags, test_flags = BUILDS[build]
    work = root / build
    (work / "mmdrv").mkdir(parents=True, exist_ok=True)
    core = work / CORE
    core.write_text(source, encoding="ascii", newline="")
    (work / "mmdrv/wkmix.h").write_bytes((SRC / "mmdrv/wkmix.h").read_bytes())
    obj = work / "wkmix.o"
    compile_c(cc, FLAGS + core_flags + ["-c", str(core), "-o", str(obj)], "the altered " + CORE)
    binary = work / "wkmix_test"
    compile_c(cc, FLAGS + test_flags + objects[build] + [str(obj), "-lm", "-o", str(binary)], "wkmix_test")
    run = subprocess.run([str(binary)], text=True, capture_output=True, timeout=300)
    return run.returncode, run.stderr


def selftest():
    cc = shlex.split(os.environ.get("CC", "cc"))
    source = (SRC / CORE).read_text(encoding="ascii")
    caught = 0
    for name in (CORE, "mmdrv/wkmix.h"):
        lines = widths((SRC / name).read_text(encoding="ascii"))
        if lines:
            raise AssertionError("control: %s holds a value in a type of unstated width at lines %s" % (name, lines))
    for label, old, new in WIDTHS:
        if not widths(changed(source, old, new)):
            raise AssertionError(label + ": the width rule passed")
        caught += 1
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        objects = prepare(cc, root)
        for build in BUILDS:
            code, errors = run_build(cc, root, objects, build, source)
            if code:
                raise AssertionError("control: the %s build failed on the unaltered source: %s" % (build, errors))
        for label, check, where, old, new in ALTERATIONS:
            altered = changed(source, old, new)
            for build in (("int16",) if where == "int16" else BUILDS):
                code, errors = run_build(cc, root, objects, build, altered)
                if code != 1:
                    raise AssertionError("%s: the %s build exited %d, not 1, its failed-check status: %s"
                                         % (label, build, code, errors[-2000:]))
                if "FAIL %s (line " % check not in errors:
                    raise AssertionError("%s: the %s build failed elsewhere, not in %r: %s"
                                         % (label, build, check, errors[-2000:]))
            if where == "int16":
                code, errors = run_build(cc, root, objects, "host", altered)
                if code:
                    raise AssertionError("%s: the host build failed too, so the 16-bit build is not what catches it: %s"
                                         % (label, errors[-2000:]))
            caught += 1
    print("wkmix_alter: controls passed, %d alterations rejected" % caught)


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit(__doc__)
    selftest()
