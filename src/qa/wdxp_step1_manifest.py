"""Check the step 1 capability matrix and its XP SP3 import comparison.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import csv
import io
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / "docs/testing/wdm-120-surface"
PROFILES = (
    "95 retail", "95 OSR2", "NT 3.1", "NT 3.50", "NT 3.51", "NT 4.0",
    "98 FE", "98 SE", "Me", "2000 RTM", "2000 SP1", "2000 SP3", "2000 SP4",
)
LOCKS = (
    ("hal.dll", "KeAcquireInStackQueuedSpinLock"),
    ("hal.dll", "KeReleaseInStackQueuedSpinLock"),
    ("ntoskrnl.exe", "KeAcquireInStackQueuedSpinLockAtDpcLevel"),
    ("ntoskrnl.exe", "KeReleaseInStackQueuedSpinLockFromDpcLevel"),
)
FLUSH = ("ntoskrnl.exe", "KeFlushQueuedDpcs")
VERSION = ("ntoskrnl.exe", "RtlGetVersion")
PAIRS = (*LOCKS, FLUSH, VERSION)
LIB_MODULE = {"hal.lib": "hal.dll", "ntoskrnl.lib": "ntoskrnl.exe"}
DEFAULT = {"exact", "system", "hosted-pending", "legacy-partial"}


def capabilities():
    with (DATA / "xp-step1-capabilities.csv").open(encoding="ascii", newline="") as f:
        reader = csv.DictReader(f)
        assert reader.fieldnames == ["module", "name", *PROFILES]
        rows = list(reader)
    assert [(row["module"], row["name"]) for row in rows] == list(PAIRS)
    locks = ("hosted-pending",) * 2 + ("legacy-partial",) * 4 + ("held",) * 7
    flush = ("opt-in-partial",) * 2 + ("held",) * 11
    version = ("held",) * 5 + ("opt-in-partial",) + ("held",) * 3 + ("opt-in-partial",) * 4
    for row, expected in zip(rows, [locks] * len(LOCKS) + [flush, version]):
        assert tuple(row[profile] for profile in PROFILES) == expected
    return {(row["module"], row["name"]): row for row in rows}


def comparison(manifest, after):
    reports = io.StringIO()
    writer = csv.writer(reports, lineterminator="\n")
    writer.writerow(("profile", "image", "module", "name", "provider",
                     "default binds", "option-enabled binds"))
    with (DATA / "xp-surface.csv").open(encoding="ascii", newline="") as f:
        audit = {(LIB_MODULE[row["library"]], row["name"]): row
                 for row in csv.DictReader(f) if row["library"] in LIB_MODULE}
    for profile in PROFILES:
        for pair in PAIRS:
            row = audit[pair]
            baseline = row["WINWDM.386" if profile.startswith("95 ") else profile]
            if after:
                provider = manifest[pair][profile]
            else:
                provider = {"missing": "held", "partial": "legacy-partial"}.get(baseline, baseline)
            drivers = row["drivers"].split("|")
            assert len(drivers) == int(row["demand count"]) and all(drivers)
            for driver in drivers:
                default = provider in DEFAULT
                opted = default or provider == "opt-in-partial"
                assert not (after and baseline != "missing" and not default), (profile, driver, pair)
                writer.writerow((profile, driver, *pair, provider, int(default), int(opted)))
    return reports.getvalue()


def selftest(write=False):
    manifest = capabilities()
    allow = ROOT / "scripts/imports/wwxplock.sys.allow"
    imports = {row for row in allow.read_text(encoding="ascii").splitlines()
               if row and not row.startswith("#")}
    assert imports == {"!".join(pair) for pair in LOCKS} | {
        "hal.dll!KeGetCurrentIrql", "ntoskrnl.exe!DbgPrint",
    }
    for after in (False, True):
        path = DATA / ("xp-step1-after.csv" if after else "xp-step1-before.csv")
        expected = comparison(manifest, after)
        if write:
            path.write_bytes(expected.replace("\n", "\r\n").encode("ascii"))
        assert path.read_text(encoding="ascii") == expected, path.name
    print("wdxp_step1_manifest: 6 pairs, 13 profiles, no lost default binding in the audited step 1 pairs")


if __name__ == "__main__":
    if sys.argv[1:] not in ([], ["selftest"], ["--write"]):
        raise SystemExit("usage: wdxp_step1_manifest.py [selftest | --write]")
    selftest(sys.argv[1:] == ["--write"])
