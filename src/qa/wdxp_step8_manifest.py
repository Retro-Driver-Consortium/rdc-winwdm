"""Check step 8 bindings and audited image coverage against both baselines.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
import signal
import subprocess
import tempfile
from pathlib import Path

from wdxp_step1_manifest import DATA, PROFILES, ROOT
from wdxp_step2_manifest import check_allowlist, rows, verify
from wdxp_step3_manifest import IMPORTS_SHA256, output, providers
from wdxp_step4_manifest import default, option
from xp_surface import mkw120stub, native_cover, nt_cover, source_tables, wdm
import wkw120list
from vmm_entry_test import body
from wdxp_step1_alter import CC, FLAGS

KERNEL = "ntoskrnl.exe"
COPY, PARSE, BITMAP, NEGATE, DIVIDE = (
    "RtlCopyString", "RtlCharToInteger", "RtlFindNextForwardRunClear",
    "RtlLargeIntegerNegate", "RtlLargeIntegerDivide",
)
LEGACY = {"RtlUpcaseUnicodeChar", "RtlUpcaseUnicodeString"}
FOLDING = LEGACY | {"RtlCompareString", "RtlEqualString", "RtlPrefixUnicodeString",
                    "RtlUpperChar", "RtlUpperString"}
EXACT = {COPY, PARSE, BITMAP, NEGATE}
PAIRS = tuple((KERNEL, name) for name in sorted(EXACT | FOLDING | {DIVIDE}))
SRC = ROOT / "src"


def source(file):
    return (SRC / file).read_text(encoding="ascii")


def check_resolver(loader):
    lookup = body(loader, "WkLoaderLookup")
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        include = directory / "wdxp_upcase_resolver.inc"
        image = directory / "resolver"
        option_regression = (
            "a = WkRtl95UnicodeLookup(name, optedIn);\n            if (a) return !halModule ? a : NULL;",
            "a = WkRtl95UnicodeLookup(name, optedIn);\n            if (a && optedIn) return !halModule ? a : NULL;",
        )
        for altered in (False, True):
            actual = lookup.replace(*option_regression) if altered else lookup
            assert not altered or actual != lookup
            include.write_text("PVOID WkLoaderLookup(const char *module, const char *name) {"
                               + actual + "}\n", encoding="ascii")
            subprocess.run([*CC, *FLAGS, "-I" + str(directory),
                            str(SRC / "qa/wdxp_upcase_resolver_test.c"), "-o", str(image)],
                           check=True, timeout=30)
            result = subprocess.run([image], cwd=directory, capture_output=True, text=True, timeout=10)
            if altered:
                assert result.returncode == -signal.SIGABRT and "RtlUpcaseUnicodeChar" in result.stderr
            else:
                result.check_returncode()


def capability(baseline, nt_exports):
    tables = source_tables([SRC / p for p in ("kernel/wdmrtl.c", "kernel/wdmext.c",
                                             "kernel/vxd_reg.c")], wdm.VMM_KINDS)
    assert EXACT - {BITMAP} <= tables["WkRtlExports"]
    assert BITMAP in tables["WkExtExports"]
    assert LEGACY <= tables["WkRegistryExports"]
    assert tables["WkRtlXpApproximateExports"] == FOLDING
    assert not any(DIVIDE in table for table in tables.values())
    loader = source("kernel/vxd_loader.c")
    lookup = source("kernel/vxd_lookup.c").split("PVOID WkLoaderLookupWdm(", 1)[1]
    assert "WkLoaderLookupTables(base, optedIn, name)" in lookup.split("\n}", 1)[0]
    assert loader.index("WkLoaderLookupWdm(stage2Exports") < loader.index("WkRtlXpApproximateLookup")
    assert "WkRtlXpApproximateLookup(name, optedIn)" in loader
    host = source("host/hexport.c")
    for table in ("WkRtlExports", "WkExtExports"):
        assert host.index('real("ntoskrnl.exe", name, usbdTable)') < host.index(f"if ((p = lookup((const WH_EXPORT *){table}, name)))")
    assert "return WkRtlXpApproximateLookup(name, TRUE);" in source("kernel/wkw120.c")
    for name in EXACT | FOLDING:
        entry, = [d for d in wkw120list.names() if d["name"] == name]
        assert (entry["module"], entry["library"]) == (KERNEL, "WKW120.SYS")
        assert entry["flags"] == (wkw120list.W120_XP_EXTRA |
                                  (wkw120list.W120_OPTION if name in FOLDING else 0))
    # Record 0090 added the 98 family's form with its own late detector;
    # its states stay this step's receipt and step 13 carries the change.
    divide, = [d for d in wkw120list.names() if d["name"] == DIVIDE]
    assert (divide["module"], divide["library"], divide["flags"]) == (KERNEL, "WKW120.SYS", wkw120list.W120_XP_EXTRA)
    assert not {pair[1] for pair in PAIRS}.intersection(
        set(mkw120stub.supplement_names(mkw120stub.NATIVE))
        | set(mkw120stub.option_names(mkw120stub.NATIVE))
        | set(mkw120stub.OVERRIDE_NAMES)
    )
    native = native_cover(PAIRS, first_edition_later=False)
    nt = nt_cover(PAIRS, nt_exports) if nt_exports else None
    result = {}
    for pair in PAIRS:
        name = pair[1]
        vmm = ("exact" if name in EXACT else "legacy-partial" if name in LEGACY
               else "opt-in-partial" if name in FOLDING else "held")
        hosted = ("exact" if name == BITMAP else "system",) * 4
        later = tuple(native[profile][pair] for profile in PROFILES[6:])
        expected98 = "exact" if name in EXACT else "partial" if name in FOLDING else "missing"
        assert later == (expected98,) * 3 + ("system",) * 4, (pair, later)
        old = baseline[pair]
        assert old[2:6] == (("held" if name == BITMAP else "system",) * 4), (pair, old)
        if nt:
            assert tuple(nt[profile][pair] for profile in PROFILES[2:6]) == hosted
        assert old[0] == ("exact" if name in LEGACY else "held"), (pair, old)
        state98 = {"partial": "opt-in-partial", "missing": "held"}.get(expected98, expected98)
        result[pair] = (vmm,) * 2 + hosted + (state98,) * 3 + later[3:]
    return result


def audited_imports(audit):
    imports = defaultdict(set)
    for pair, row in audit.items():
        for image in row["drivers"].split("|"):
            imports[image].add(pair)
    return imports


def full_imports(path, audit, previous):
    assert hashlib.sha256(path.read_bytes()).hexdigest() == IMPORTS_SHA256, path
    imports = defaultdict(set)
    with path.open(encoding="ascii", newline="") as file:
        for row in csv.DictReader(file):
            pair = row["module"], row["name"]
            if pair in previous:
                images = row["drivers"].split("|")
                assert len(images) == int(row["demand count"]), pair
                if pair in audit:
                    assert images == audit[pair]["drivers"].split("|"), pair
                for image in images:
                    imports[image].add(pair)
    return imports


IMAGE_COLUMNS = (
    "profile", "image", "original default", "previous default", "current default",
    "previous option", "current option", "step 8 pairs changed",
)


def compare(imports, baseline, previous, current, whole=False):
    detail, images = [], []
    for i, profile in enumerate(PROFILES):
        for pair in current:
            assert all(not default(matrix[pair][i]) or default(current[pair][i])
                       for matrix in (baseline, previous)), (profile, pair)
        for image, pairs in sorted(imports.items()):
            affected = sorted(pairs.intersection(PAIRS))
            states = (baseline, previous, current)
            bounds = tuple(int(all(default(matrix[pair][i]) for pair in pairs)) for matrix in states)
            assert not (bounds[0] or bounds[1]) or bounds[2], (profile, image)
            if not affected:
                continue
            options = tuple(int(all(option(matrix[pair][i]) for pair in pairs))
                            for matrix in (previous, current))
            changed = "|".join(pair[1] for pair in affected if previous[pair][i] != current[pair][i])
            images.append((profile, image, *bounds, *options, changed))
            if whole:
                continue
            for pair in affected:
                provider = tuple(matrix[pair][i] for matrix in states)
                detail.append((profile, image, *pair, *provider, *map(default, provider), option(provider[-1])))
        if not whole:
            tally = Counter(current[pair][i] for pair in PAIRS)
            print(f"{profile}: {tally['exact']} exact, {tally['system']} native, "
                  f"{tally['legacy-partial']} retained partial, {tally['opt-in-partial']} opt-in, "
                  f"{tally['held']} held, 0 default losses (original / previous)")
    return detail, images


def selftest(write=False, imports=None, nt_exports=None):
    check_resolver(source("kernel/vxd_loader.c"))
    audit, baseline, previous = providers()
    for step in (1, 2, 4, 5, 6, 7):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            pair = row["module"], row["name"]
            assert pair not in PAIRS
            if pair in previous:
                previous[pair] = tuple(row[profile] for profile in PROFILES)
    assert set(PAIRS) <= audit.keys()
    assert len(PAIRS) == 12 and sum(len(audit[pair]["drivers"].split("|")) for pair in PAIRS) == 66
    after = capability(baseline, nt_exports)
    current = previous | after

    for probe, names in (("wwxprtl", EXACT), ("wwxpnls", FOLDING | {"RtlFreeUnicodeString"}),
                         ("wwxpup", LEGACY | {"RtlFreeUnicodeString"}),
                         ("wwxpdiv", {DIVIDE}), ("wwxpdvf", {DIVIDE, "_except_handler3"})):
        check_allowlist(probe, [(KERNEL, name) for name in names | {"DbgPrint"}])
    detail, images = compare(audited_imports(audit), baseline, previous, current)
    assert len(detail) == 66 * len(PROFILES)
    verify(DATA / "xp-step8-capabilities.csv", output(
        ("module", "name", *PROFILES), ((*pair, *after[pair]) for pair in PAIRS),
    ), write)
    verify(DATA / "xp-step8-comparison.csv", output((
        "profile", "image", "module", "name", "original provider", "previous provider",
        "current provider", "original default", "previous default", "current default",
        "current option",
    ), detail), write)
    verify(DATA / "xp-step8-images.csv", output(IMAGE_COLUMNS, images), write)
    if imports:
        _, full = compare(full_imports(imports, audit, previous), baseline, previous, current, whole=True)
        verify(DATA / "xp-step8-full.csv", output(IMAGE_COLUMNS, full), write)
    print("wdxp_step8_manifest: 12 pairs, 66 image imports, 13 profiles, 0 default losses")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    parser.add_argument("--nt-exports", type=Path)
    args = parser.parse_args()
    selftest(args.write, args.imports, args.nt_exports)
