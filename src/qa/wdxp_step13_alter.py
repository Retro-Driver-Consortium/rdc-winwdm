"""Exercise step 13 reporting policy with altered inventory and proof.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_alter import check
from wdxp_step10_alter import data_case
from wdxp_step13_manifest import PROFILES, SURFACE, LIB_MODULE, matrix, readiness, results, rows


def evaluate(default, opted, detected=True, published=True):
    return readiness(default, opted, detected=detected, published=published)


def complete_surface(size):
    return {("ntoskrnl.exe", str(i)): ("exact", True, True) for i in range(size)}


def selftest():
    floor, xp = complete_surface(466), complete_surface(148)
    complete = floor, xp
    assert evaluate(complete, complete) == (True, True)
    assert evaluate(complete, complete, detected=False) == (False, False)
    assert evaluate(complete, complete, published=False) == (False, False)
    for state, bound, verified in (
        ("held", False, False),
        ("missing", False, False),
        ("unknown", True, True),
        ("native-verified", True, False),
    ):
        altered = floor, xp | {("ntoskrnl.exe", "0"): (state, bound, verified)}
        assert evaluate(altered, altered) == (False, False)
    default = floor, xp | {("ntoskrnl.exe", "0"): ("option-only", False, True)}
    opted = floor, xp | {("ntoskrnl.exe", "0"): ("option-only", True, True)}
    assert evaluate(default, opted) == (False, True)
    assert evaluate(opted, opted) == (False, True)
    assert evaluate(complete, default) == (True, False)
    assert evaluate(complete, (floor, {})) == (True, False)

    pairs = {(LIB_MODULE[r["library"]], r["name"]) for r in results(SURFACE)[2]}
    matrix(pairs)
    for alteration in ("drop", "module", "profile", "state", "invented-exact"):
        def read(path):
            records = rows(path)
            if path != "xp-step12-capabilities.csv":
                return records
            if alteration == "drop":
                return records[1:]
            key, value = {
                "module": ("module", "wrong.sys"),
                "profile": ("backend", "held"),
                "state": (PROFILES[0], "unknown"),
                "invented-exact": (PROFILES[0], "exact"),
            }[alteration]
            records[0][key] = value
            return records

        try:
            matrix(pairs, read)
        except AssertionError:
            pass
        else:
            raise AssertionError(f"invalid receipt passed: {alteration}")
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        data_case(directory)
        wrap = "                    address = WhPortWrap(name, address);"
        data_case(directory, "host/hload.c", wrap,
                  wrap + "\n                else if (!target) address = (PVOID)WhPortWrap;",
                  "image.iat[0] == (ULONG)(ULONG_PTR)&hostHighestUserAddress")
        check(directory, "publication control", "wkw120vxd.c", None, None,
              "wkw120vxd_test.c", [])
        add = "        rc = loader->AddTable(loader->Ctx, &es->Table, entry->Module, kept, kept, 1,"
        check(directory, "premature supplement snapshot", "wkw120vxd.c", add,
              "        if (libs[l].SetRegistered) libs[l].SetRegistered(libs[l].Registered, 0);\n" + add,
              "wkw120vxd_test.c", [], failure="world.SetRegistered == 1")

    print("wdxp_step13_alter: missing pair, wrong module, extra profile and invented state caught")
    print("wdxp_step13_alter: executable data address and premature supplement snapshot caught")
    print("wdxp_step13_alter: independent gates reject partial defaults, unverified native rows and failed publication")


if __name__ == "__main__":
    selftest()
