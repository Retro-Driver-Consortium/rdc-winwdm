"""Exercise step 13 reporting policy with altered inventory and proof.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_alter import SRC, check
from wdxp_step10_alter import data_case
from wdxp_step13_manifest import (
    CRITICAL, DELAY, EVENTS, FAMILY98, FE_CONDITION, LIB_MODULE, MERGE, ORIGIN98, PRIVILEGE,
    FE_SYNCH_CONDITION, SCOPED_CONDITION, PROFILES, SURFACE, SYNCH, binding_report, matrix, readiness, results, rows, step12, comparison, inventory, provider_states, providers,
)


def evaluate(default, opted, detected=True, published=True):
    return readiness(default, opted, detected=detected, published=published)


def complete_surface(size):
    return {("ntoskrnl.exe", str(i)): ("exact", True, True) for i in range(size)}


def landed_cases(pairs):
    landed, _, origin = matrix(pairs)
    reported = {(profile, (module, name)): (status, bound, opted, blocker, condition, state)
                for profile, _, module, name, status, bound, opted, _, state, blocker, condition
                in binding_report(pairs, landed, origin)}
    # The 98-family resolver is the source of the 98 rows only.
    for profile, _, module, name, *_, source, _, _, _ in binding_report(pairs, landed, origin):
        if (module, name) in CRITICAL | {DELAY} and profile not in FAMILY98:
            assert source != ORIGIN98, (profile, name, source)
        if (module, name) in CRITICAL | {DELAY} and profile in FAMILY98:
            assert source == ORIGIN98, (profile, name, source)
    for profile in PROFILES:
        legacy = profile in PROFILES[:9]
        for name in step12.RANGES:
            classification, state = ("exact", "exact") if legacy else ("native-verified", "system")
            assert reported[profile, (step12.KERNEL, name)] == (
                classification, 1, 1, "", "", state), (profile, name)
        expected_merge = (("held", 0, 0, "No qualified range-list merge provider.", "", "held")
                          if legacy else ("native-verified", 1, 1, "", "", "system"))
        assert reported[profile, MERGE] == expected_merge, profile
    for profile in FAMILY98:
        assert reported[profile, PRIVILEGE][:3] == ("default-retained", 1, 1)
        assert "KernelMode TRUE" in reported[profile, PRIVILEGE][3]
        assert "UserMode FALSE (class C)" in reported[profile, PRIVILEGE][3]
        for pair in DELAY, SYNCH:
            status, bound, opted, blocker, condition, _ = reported[profile, pair]
            if pair == SYNCH and profile == "98 FE":
                # Published to every driver on FE, which has no HAL export.
                assert condition == FE_SYNCH_CONDITION and blocker == "", (profile, pair)
                assert (status, bound, opted) == ("exact", 1, 1), profile
            else:
                assert condition == SCOPED_CONDITION and "Native load" in blocker, (profile, pair)
                assert (status, bound, opted) == ("default-retained", 1, 1), (profile, pair)
        for pair in EVENTS:
            assert reported[profile, pair][:3] == ("default-retained", 1, 1)
            assert r"\BaseNamedObjects" in reported[profile, pair][3]
        for pair in CRITICAL:
            status, bound, opted, blocker, condition, _ = reported[profile, pair]
            assert "Class B" in blocker
            if profile == "98 FE":
                assert (status, bound, opted, condition) == ("conditional", 0, 0, FE_CONDITION)
            else:
                assert (status, bound, opted, condition) == ("default-retained", 1, 1, "")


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
    landed_cases(pairs)
    landed, _, _ = matrix(pairs)
    checkpoint = provider_states(inventory())
    _, original, _ = providers()
    security = "ntoskrnl.exe", "ObGetObjectSecurity"
    frame = "ntoskrnl.exe", "RtlWalkFrameChain"
    images = {"security.sys": {security, frame}, "frame.sys": {frame}}
    nt31 = {row[1]: row for row in comparison(images, pairs, original, landed, checkpoint)
            if row[0] == "NT 3.1"}
    assert nt31["security.sys"][4] == 0 and nt31["frame.sys"][4] == 1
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
        generated = directory / "wkw120vxdlist.c"
        subprocess.run([sys.executable, "-I", "-B", str(SRC / "installer" / "wkw120list.py"),
                        str(generated)], check=True)
        data_case(directory, "host/hload.c", "    if (refuse1394(name, name)) return STATUS_NOT_SUPPORTED;\n",
                  "", "loadTestImage(names[i], &loaded) == STATUS_NOT_SUPPORTED", args=())
        check(directory, "publication control", "wkw120vxd.c", None, None,
              "wkw120vxd_test.c", [], helpers=(generated,))
        add = "        if (kept && !wkRegisterNames(loader, es, &es->Ordinary,"
        check(directory, "premature supplement snapshot", "wkw120vxd.c", add,
              "        if (kept && lib->SetRegisteredLevel)\n"
              "            lib->SetRegisteredLevel(lib->Registered, 0, 0x600);\n" + add,
              "wkw120vxd_test.c", [], helpers=(generated,), failure="world.SetRegistered == 1")

    print("wdxp_step13_alter: missing pair, wrong module, extra profile and invented state caught")
    print("wdxp_step13_alter: executable data address and premature supplement snapshot caught")
    print("wdxp_step13_alter: independent gates reject partial defaults, unverified native rows and failed publication")


if __name__ == "__main__":
    selftest()
