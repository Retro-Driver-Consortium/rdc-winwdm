"""Run qa/audiopage_test.c against altered copies of gui/audiopage.c.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

Each alteration undoes one rule of design record 0170, section 14, and must
fail the check that guards it. The unaltered source passes.

    python3 -I -B qa/audiopage_alter.py selftest
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
# (check that must fail, old, new)
ALTERATIONS = (
    ("values", "use[s] != read->values[s] && ", ""),
    ("values", "read->values[WK_AUDIO_SETTING_MIXER] == 2 ? mixerEvery : mixerText", "mixerText"),
    ("best", "WK_AUDIO_BEST_OFFERED;", "read->use.BestAllowed;"),
    ("best", "use[WK_AUDIO_SETTING_QUALITY] = read->use.Quality;", "use[WK_AUDIO_SETTING_QUALITY] = read->use.QualitySetting;"),
    ("best", "    if (!read->answered) return;\n", ""),
    ("refused", "read->writable && read->runner", "read->runner"),
    ("refused", "read->runner && !read->running", "read->runner"),
    ("refused", "read->runner && !read->running", "!read->running"),
    ("refused", "read->installed && read->writable", "read->writable"),
    ("command", "read->values[WK_AUDIO_SETTING_MIXER] == 2 ? 2 : 1;", "1;"),
    ("command", "> capacity", "> capacity + 1"),
)


def build(cc, work, source):
    (work / "audiopage.c").write_text(source, encoding="ascii")
    binary = work / "audiopage_test"
    subprocess.run(cc + ["-I" + str(SRC / "include"), "-I" + str(SRC / "gui"), "-std=c99", "-Wall", "-Wextra", "-O2",
                         str(SRC / "qa/audiopage_test.c"), str(work / "audiopage.c"), "-o", str(binary)], check=True)
    done = subprocess.run([str(binary)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return done.returncode, done.stdout


def selftest():
    cc = shlex.split(os.environ.get("CC", "cc"))
    source = (SRC / "gui/audiopage.c").read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        code, output = build(cc, work, source)
        if code:
            raise SystemExit("audiopage_alter: the source as it is fails: " + output)
        for check, old, new in ALTERATIONS:
            if source.count(old) != 1:
                raise SystemExit("audiopage_alter: not one place to alter: " + old)
            code, output = build(cc, work, source.replace(old, new))
            if code == 0 or "FAIL %s (line" % check not in output:
                raise SystemExit("audiopage_alter: %r not caught by %s: %s" % (new or old, check, output))
    print("audiopage_alter: %d altered copies rejected" % len(ALTERATIONS))


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit(__doc__)
    selftest()
