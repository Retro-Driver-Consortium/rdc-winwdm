"""Check that translator fixtures catch OID, wait and timer regressions.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import tempfile

from wdxp_step1_alter import CC, FLAGS, SRC


def selftest():
    c = "wkntr.c"
    h = "wkntr_oid.h"
    cases = (
        (c, "discover = t->Oids != 0;", "discover = 0;", b"FAIL"),
        (c, "queued = t->State == WKT_BOUND && finishDiscoveryLocked(t) && t->Open;",
         "queued = t->Open && finishDiscoveryLocked(t);", b"FAIL"),
        (c, "int includeList = polls < WKT_OID_DISCOVERY_MS / 10;",
         "int includeList = 1;", b"FAIL"),
        (c, "t->Sys->Sleep(t->Sys->Context, 10);\n                        if (includeList) ++polls;",
         "t->Sys->Sleep(t->Sys->Context, 0);", b"startup still waiting for the unanswered OID list"),
        (c, "        if (waited >= limit) {",
         "        if (waited >= limit) {\n"
         "            while (waitSeconds == 2) t->Sys->Sleep(t->Sys->Context, WKT_STEP_MS);",
         b"FAIL start-timeout: simulated sleep passed an hour"),
        (c, "    t->Open = 0;\n    r = abandonForwardedOidLocked(t->Oids);",
         "    t->Open = 0;\n"
         "    if (t->Oids && t->Oids->Phase == WKT_OID_PENDING)\n"
         "        t->Oids->Complete(t->Sys->Context, t->Oids->Set, WKN_FAILURE);\n"
         "    r = abandonForwardedOidLocked(t->Oids);", b"FAIL"),
        (c, "    else if (t->Oids)\n        abandonForwardedOidLocked(t->Oids);",
         "", b"FAIL classified OIDs"),
        (c, "    if (r) completeForwardedOid(t, r, set, oidStatus);",
         "    if (r) freeForwardedOid(t->Oids, r);", b"FAIL classified OIDs"),
        (c, "    if (r) completeForwardedOid(t, r, set, oidStatus);\n    if (!handle) return WKN_SUCCESS;",
         "    if (r && handle) completeForwardedOid(t, r, set, oidStatus);\n"
         "    if (!handle) return WKN_SUCCESS;", b"FAIL classified OIDs"),
        (h, "if (sequence == o->Sequence && o->Phase != WKT_OID_IDLE) {",
         "if (o->Phase != WKT_OID_IDLE) {", b"FAIL classified OIDs"),
        (h, "schedule = t->Open;", "schedule = 0;", b"FAIL"),
        (h, "schedule = r->Answered && t->Open;", "schedule = 0;", b"FAIL"),
    )
    ndis = SRC / "ndis"
    sources = {name: (ndis / name).read_text(encoding="ascii") for name in (c, h)}
    with tempfile.TemporaryDirectory(prefix="wkntr-oid-") as temporary:
        root = Path(temporary)
        image = root / "wkntr"
        for name, before, after, failure in ((None, "", "", b""), *cases):
            for source, original in sources.items():
                if source == name:
                    assert original.count(before) == 1, before
                    original = original.replace(before, after)
                (root / source).write_text(original, encoding="ascii")
            subprocess.run([*CC, *FLAGS, "-pthread", "-I" + str(ndis),
                            str(SRC / "qa/wkntr_test.c"), str(root / c),
                            str(ndis / "wknimage.c"), str(ndis / "ndispure.c"),
                            "-o", str(image)], check=True)
            result = subprocess.run([str(image)], cwd=root, capture_output=True, timeout=30)
            if name:
                assert result.returncode == 1 and failure in result.stdout, (before, result)
            else:
                result.check_returncode()

        mini = "wkn3mini.c"
        original = (ndis / mini).read_text(encoding="ascii")
        for before, after, failure in (
            ("    WkTrOpen(&m->Nt.Core);",
             "    WkTrOpen(&m->Nt.Core);\n"
             "    NdisMInitializeTimer(&m->OidTimer, handle, (WKN_PTR)discoveryTimeout, m);",
             b"t && t != drainTimer && !discoveryTimer"),
            ("    WkTrStop(&m->Nt.Core);",
             "    NdisMCancelTimer(&m->Timer, &cancelled);\n    WkTrStop(&m->Nt.Core);",
             b"drainCancels == 1 && discoveryCancels == 1"),
            ("    WkTrStop(&m->Nt.Core);",
             "    NdisMCancelTimer(&m->OidTimer, &cancelled);\n    WkTrStop(&m->Nt.Core);",
             b"drainCancels == 1 && discoveryCancels == 1"),
        ):
            assert original.count(before) == 1, before
            (root / mini).write_text(original.replace(before, after), encoding="ascii")
            subprocess.run([*CC, *FLAGS, "-fshort-wchar", "-I" + str(ndis),
                            "-I" + str(SRC / "qa/wkndis_host"), "-I" + str(SRC / "qa"),
                            str(SRC / "qa/wkn3mini_test.c"), str(root / mini), "-o", str(image)], check=True)
            result = subprocess.run([str(image)], cwd=root, capture_output=True, timeout=30)
            assert result.returncode == 1 and failure in result.stdout, (before, result)
    print("wkntr_oid_alter: OID abandonment, stale answers, discovery, wakeups, waits and timers caught")


if __name__ == "__main__":
    selftest()
