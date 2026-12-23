#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""selftest: planted faults in HOSTCTL's KMDF repair rule (record 0101,
amendment for NT 3.1 to 3.51, "HOSTCTL"): each altered copy of
qa/hostctl_kmdf_route.h must make qa/hostctl_kmdf_route_test.c fail; an
altered copy that does not build fails this check."""

import os
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]

ALTERATIONS = (
    # The broken-selection check on Route alone: a stale Route of own under
    # a valid PendingRoute of microsoft taken for a broken selection.
    ("route-not-effective",
     "    return pending == HC_KMDF_PENDING_NONE && routeOwn;\n",
     "    return pending != HC_KMDF_PENDING_MALFORMED && routeOwn;\n"),
    # A valid PendingRoute of own not taken as the selection.
    ("pending-own-ignored",
     "    if (pending == HC_KMDF_PENDING_OWN) return 1;\n    return pending == HC_KMDF_PENDING_NONE && routeOwn;\n",
     "    return pending == HC_KMDF_PENDING_NONE && routeOwn;\n"),
    # The build asked about outside an effective own selection.
    ("build-asked-always",
     "                                 HcKmdfEffectiveOwn(pending, routeOwn) && ownMissing(context))\n",
     "                                 ownMissing(context))\n"),
    # An unreadable PendingRoute taken as none.
    ("unreadable-pending-repairs",
     "    if (pending < 0) return HC_KMDF_ROUTE_REFUSE;\n",
     "    if (pending < 0) pending = HC_KMDF_PENDING_NONE;\n"),
    # A healthy switch without a snapshot written online (no lock).
    ("healthy-online",
     "    return mode == HC_KMDF_ROUTE_NORMAL ? HC_KMDF_WRITE_OFFLINE : write;\n",
     "    return write;\n"),
    # A healthy offline switch skipping Microsoft's pair check.
    ("healthy-skips-pair",
     "    cleared = mode == HC_KMDF_ROUTE_REPAIR && route == WK_WDF_MICROSOFT;\n",
     "    cleared = route == WK_WDF_MICROSOFT;\n"),
    # An unregistered host refused offline.
    ("unregistered-refused",
     "    return locked && (!registered || serviceState == 1);\n",
     "    return locked && registered && serviceState == 1;\n"),
)


def main(argv):
    if argv[1:] != ["selftest"]:
        print("usage: hostctl_kmdf_route_alter.py selftest", file=sys.stderr)
        return 2
    cc = shlex.split(os.environ.get("CC", "cc"))
    header = (SRC / "qa" / "hostctl_kmdf_route.h").read_text(encoding="ascii").replace("\r\n", "\n")
    with tempfile.TemporaryDirectory() as folder:
        tree = Path(folder)
        (tree / "qa").mkdir()
        (tree / "include").mkdir()
        shutil.copy(SRC / "qa" / "hostctl_kmdf_route_test.c", tree / "qa")
        shutil.copy(SRC / "include" / "wkwdfroute.h", tree / "include")
        for case, original, altered in ALTERATIONS:
            if header.count(original) != 1:
                print("hostctl_kmdf_route_alter: expected one alteration site for " + case)
                return 1
            (tree / "qa" / "hostctl_kmdf_route.h").write_text(header.replace(original, altered, 1),
                                                              encoding="ascii")
            binary = tree / ("test-" + case)
            built = subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                                         str(tree / "qa" / "hostctl_kmdf_route_test.c"), "-o", str(binary)],
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   universal_newlines=True)
            if built.returncode:
                print(built.stdout)
                print("hostctl_kmdf_route_alter: the altered copy " + case + " does not build")
                return 1
            result = subprocess.run([str(binary)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if result.returncode == 0:
                print("hostctl_kmdf_route_alter: the altered copy " + case + " survived")
                return 1
        print("hostctl_kmdf_route_alter: %d altered repair rules caught" % len(ALTERATIONS))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
