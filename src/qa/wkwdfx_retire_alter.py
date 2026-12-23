"""Run wkwdfx_test against altered copies of WKWDFX (record 0180, section 5).

Each alteration takes out one rule of the 9x refusal or of retire9x; the host
test must fail on every one and pass on the unaltered sources.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
WKWDFX = SRC / "qa" / "wkwdfx"
ALTERED = (
    ("the 9x install refusal dropped", "wkwdfx.c",
     "        if (!WkwdfxLaysPair(GetVersion())) {\n            printf(\"%s\\n\", WKWDFX_9X_REFUSAL);\n"
     "            return WKWDFX_USAGE;\n        }\n        install = 1;",
     "        install = 1;"),
    ("the 9x extraction refusal dropped", "wkwdfx_win.c",
     "    if (!WkwdfxLaysPair(GetVersion())) {\n        printf(\"%s\\n\", WKWDFX_9X_REFUSAL);\n"
     "        return WKWDFX_USAGE;\n    }\n    mutex = WkwdfxWinLock();",
     "    mutex = WkwdfxWinLock();"),
    ("the pair laid on 9x", "wkwdfx_core.c",
     "    return !(version & 0x80000000UL);", "    return version || 1;"),
    ("a prepared journal rolled forward", "wkwdfx_core.c",
     "    if (p->kind == WKWDFX_PENDING_REMOVE || p->state == WKWDFX_PENDING_COMMITTED) {",
     "    if (p->kind == WKWDFX_PENDING_REMOVE || p->state || 1) {"),
    ("the group rule dropped from the removal", "wkwdfx_core.c",
     "    if (io->service_group) {\n        /* By the live values",
     "    if (0) {\n        /* By the live values"),
    ("the group rule dropped from the rollback", "wkwdfx_core.c",
     "    belongs = group_belongs(io, p, live, blocking);\n    if (belongs <= 0)",
     "    belongs = group_belongs(io, p, live, blocking) < 0 ? -1 : 1;\n    if (belongs <= 0)"),
    ("ImagePath not last of the group", "wkwdfx_core.c",
     "{0, 2, 3, 4, WKWDFX_SERVICE_IMAGE};", "{WKWDFX_SERVICE_IMAGE, 0, 2, 3, 4};"),
    ("the journal's own folder not checked", "wkwdfx_core.c",
     "    return pending && !WkwdfxEqual(pending->dir, dir) ? WKWDFX_OWNERSHIP : WKWDFX_OK;",
     "    return WKWDFX_OK;"),
    ("a journal snapshot's owner not checked", "wkwdfx_core.c",
     "        own[2] = retire_owner(&pending->after[WKWDFX_MARKER], dir);",
     "        own[2] = 1;"),
    ("a sharing violation taken for a failure", "wkwdfx_core.c",
     "    if (r->locked(r->io->context)) {", "    if (0) {"),
    ("a sharing violation of the first read forgotten", "wkwdfx_core.c",
     "        if (!known_image[i] && r->locked(c)) {", "        if (!known_image[i] && r->locked(c) && 0) {"),
    ("a restored original not named by a replay", "wkwdfx_core.c",
     "p.kind == WKWDFX_PENDING_REMOVE && i < WKWDFX_FILE_COUNT; ++i)", "0 && i < WKWDFX_FILE_COUNT; ++i)"),
    ("a key with values or subkeys pruned", "wkwdfx_core.c",
     "        if (state < 0 || state > 1 ||", "        if (state < 0 ||"),
    ("the kit's recorded folder not checked", "wkwdfx_win.c",
     "    if (kit && !WkwdfxEqual(full, dir)) {", "    if (0) {"),
    ("an unusable InstallLocation taken for no kit", "wkwdfx_core.c",
     "        location->data[location->size - 1])\n        return -1;", "        location->data[location->size - 1])\n        return 0;"),
    ("the group rule left unset for other runs", "wkwdfx_win.c",
     "    memset(io, 0, sizeof(*io));\n", ""),
    ("an unlisted folder taken for empty", "wkwdfx_core.c",
     "    if (!listed || unread)\n        return WKWDFX_UNLISTED;", "    if (unread)\n        return WKWDFX_UNLISTED;"),
    ("a replay's kept output not reported", "wkwdfx_core.c",
     "    if (listing.left)\n        kept = 1;", "    if (!listing.left)\n        kept = kept;"),
)


def command(name, default):
    return shlex.split(os.environ.get(name, default))


def changed(source, old, new):
    assert source.count(old) == 1, old
    return source.replace(old, new)


def selftest():
    cc = command("CC", "cc")
    names = ("wkwdfx.c", "wkwdfx_win.c", "wkwdfx_core.c", "wkwdfx_core.h")
    sources = {name: (WKWDFX / name).read_bytes().decode("ascii").replace("\r\n", "\n") for name in names}
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        binary = root / "wkwdfx_test"
        env = dict(os.environ, WKWDFX_TEST_SOURCES=str(root))
        for label, name, old, new in (("control", None, None, None),) + ALTERED:
            for each in names:
                text = sources[each]
                if each == name:
                    text = changed(text, old, new)
                (root / each).write_bytes(text.replace("\n", "\r\n").encode("ascii"))
            build = subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
                                         "-I" + str(root), "-I" + str(WKWDFX),
                                         str(SRC / "qa" / "wkwdfx_test.c"), str(root / "wkwdfx_core.c"),
                                         "-o", str(binary)],
                                   cwd=SRC, text=True, capture_output=True)
            if build.returncode:
                raise AssertionError(f"{label}: does not compile " + build.stderr)
            run = subprocess.run([str(binary)], cwd=SRC, env=env, text=True, capture_output=True)
            if bool(run.returncode) != (name is not None):
                raise AssertionError(f"{label}: exit {run.returncode} " + run.stdout[-2000:] + run.stderr)
    print(f"wkwdfx_retire_alter: control passed, {len(ALTERED)} alterations of the 9x refusal "
          "and retire9x rejected")


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] != "selftest":
        sys.exit("usage: wkwdfx_retire_alter.py selftest")
    selftest()
