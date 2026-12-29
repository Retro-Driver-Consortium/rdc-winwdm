"""Compare step 7 to the original audit and the step 6 default bind set.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path

from wdxp_step1_manifest import DATA, PROFILES, ROOT
from wdxp_step2_manifest import check_allowlist, rows, verify
from wdxp_step3_manifest import image_comparison, output, providers
from wdxp_step4_manifest import default, option
from xp_surface import mkw120stub, native_cover, wdm
import wkw120list

KERNEL = "ntoskrnl.exe"
AS, PROCESS, PID, THREAD, TID, VERSION, VERIFY, MASK = (
    "MmIsThisAnNtAsSystem", "PsGetCurrentProcess", "PsGetCurrentProcessId",
    "PsGetCurrentThread", "PsGetCurrentThreadId", "PsGetVersion",
    "RtlVerifyVersionInfo", "VerSetConditionMask",
)
PAIRS = tuple((KERNEL, name) for name in sorted((AS, PROCESS, PID, THREAD, TID, VERSION, VERIFY, MASK)))


def source(path):
    return (ROOT / "src" / path).read_text(encoding="ascii")


def capabilities(baseline):
    native = native_cover(PAIRS, first_edition_later=False)
    vmm = source("kernel/vxd_loader.c")
    host = source("host/hexport.c")
    supplement = source("kernel/wkw120.c")
    stub = source("w120/wkw120stub.c")
    for name in (PROCESS, PID, THREAD, TID):
        assert name in wdm.vmm_names() and name in wdm.vmm_names(opted=True), name
    for name in (AS, MASK):
        assert f'if (same(name, "{name}")) return' in vmm
        detector, = [row for row in wkw120list.names() if row["name"] == name]
        assert detector["module"] == KERNEL and detector["flags"] == wkw120list.W120_XP_EXTRA
    assert 'return real("ntoskrnl.exe", "IoGetCurrentProcess", usbdTable);' in host
    assert host.index('if ((p = real("ntoskrnl.exe", name, usbdTable)))') < host.index('if (!WhStrICmp(name, "PsGetCurrentProcess"))')
    assert "return approximate ? WhXpVerifyVersionFallback() : NULL;" in host
    assert 'opted && WkW120PsGetVersion && WkW120NameIs(name, "RtlVerifyVersionInfo")' in supplement
    assert 'equal(name, "RtlGetVersion", 0) || equal(name, "RtlVerifyVersionInfo", 0)' in stub
    assert MASK not in mkw120stub.supplement_names(mkw120stub.NATIVE)
    assert 'equal(name, "VerSetConditionMask", 0)' in stub
    for release in mkw120stub.RELEASES_2000:
        exports = set(mkw120stub.catalog_names(mkw120stub.CATALOGS / release / "ntoskrnl.exp"))
        assert {"IoGetCurrentProcess", "KeGetCurrentThread", VERSION, TID, PID, AS} <= exports
        assert not exports.intersection({PROCESS, THREAD, MASK, VERIFY})

    result = {}
    for pair in PAIRS:
        _, name = pair
        before = baseline[pair]
        vmm_state = {
            AS: "exact", MASK: "exact", PROCESS: "legacy-partial", PID: "legacy-partial",
            THREAD: "legacy-partial", TID: "legacy-partial",
        }.get(name, before[0])
        nt = list(before[2:6])
        if name in {PROCESS, MASK}:
            nt = ["exact"] * 4
        if name == VERSION:
            nt[:3] = ["legacy-partial"] * 3
        if name == VERIFY:
            nt[-1] = "opt-in-partial"
        later = ["held" if native[p][pair] == "missing" else native[p][pair] for p in PROFILES[6:]]
        if name == VERSION:
            assert later == ["held", "exact", "exact"] + ["system"] * 4
            assert 'if (same(name, "PsGetVersion"))' in vmm
            assert 'if (WhNtVersion == 0x0310 && !WhStrICmp(name, "MmIsThisAnNtAsSystem"))' in host
            later[1:3] = ["held"] * 2  # historical receipt
        if name in {PROCESS, THREAD}:
            later[-4:] = ["exact"] * 4
        if name == VERIFY:
            later[-4:] = ["opt-in-partial"] * 4
        result[pair] = (vmm_state,) * 2 + tuple(nt + later)
    return result


def read_previous(previous):
    claimed = set()
    for step in (1, 2, 4, 5, 6):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            pair = row["module"], row["name"]
            if pair in previous:
                previous[pair] = tuple(row[p] for p in PROFILES)
            claimed.add(pair)
    assert (KERNEL, "RtlGetVersion") in claimed and not claimed.intersection(PAIRS)


def compare(audit, baseline, previous, current, write):
    imports = defaultdict(set)
    for pair, row in audit.items():
        for image in row["drivers"].split("|"):
            imports[image].add(pair)
    detail, images = [], []
    demand = set(PAIRS)
    for i, profile in enumerate(PROFILES):
        # Monotonicity on the whole modeled import universe proves there is
        # no loss even on images that were newly enabled by steps 1-6.
        for pair in current:
            assert all(not default(states[pair][i]) or default(current[pair][i])
                       for states in (baseline, previous)), (profile, pair)
        for image, pairs in sorted(imports.items()):
            affected = sorted(pairs & demand)
            if not affected:
                continue
            for pair in affected:
                states = tuple(matrix[pair][i] for matrix in (baseline, previous, current))
                detail.append((profile, image, *pair, *states, *map(default, states), option(states[-1])))
            bounds = tuple(int(all(default(matrix[pair][i]) for pair in pairs))
                           for matrix in (baseline, previous, current))
            assert not (bounds[0] or bounds[1]) or bounds[2], (profile, image)
            options = tuple(int(all(option(matrix[pair][i]) for pair in pairs))
                            for matrix in (previous, current))
            changed = "|".join(pair[1] for pair in affected if previous[pair][i] != current[pair][i])
            images.append((profile, image, *bounds, *options, changed))
        counts = Counter(current[pair][i] for pair in PAIRS)
        print(f"{profile}: {counts['exact']} exact, {counts['system']} system, "
              f"{counts['legacy-partial']} retained partial, {counts['opt-in-partial']} opt-in, "
              f"{counts['held']} held, 0 default losses (original / previous)")
    assert len(detail) == 85 * len(PROFILES)
    verify(DATA / "xp-step7-comparison.csv", output((
        "profile", "image", "module", "name", "original provider", "previous provider",
        "current provider", "original default", "previous default", "current default",
        "current option",
    ), detail), write)
    verify(DATA / "xp-step7-images.csv", output((
        "profile", "image", "original default", "previous default", "current default",
        "previous option", "current option", "step 7 pairs changed",
    ), images), write)


def selftest(write=False, imports=None):
    audit, baseline, previous = providers()
    read_previous(previous)
    assert set(PAIRS) <= audit.keys()
    after = capabilities(baseline)
    check_allowlist("wwxpid", tuple((KERNEL, n) for n in
                   ("DbgPrint", "IoGetCurrentProcess", "KeGetCurrentThread", PROCESS, THREAD)))
    check_allowlist("wwxpcond", ((KERNEL, "DbgPrint"), (KERNEL, MASK)))
    check_allowlist("wwxpsku", ((KERNEL, "DbgPrint"), (KERNEL, AS)))
    check_allowlist("wwxppid", tuple((KERNEL, n) for n in ("DbgPrint", PID, TID)))
    check_allowlist("wwxpver", tuple((KERNEL, n) for n in ("DbgPrint", VERSION, VERIFY)))
    verify(DATA / "xp-step7-capabilities.csv", output(
        ("module", "name", *PROFILES), ((*pair, *after[pair]) for pair in PAIRS),
    ), write)
    current = previous | after
    compare(audit, baseline, previous, current, write)
    if imports:
        candidate = {(profile, pair): states[i] for pair, states in current.items()
                     for i, profile in enumerate(PROFILES)}
        verify(DATA / "xp-step7-full.csv",
               image_comparison(imports, audit, baseline, previous, candidate), write)
    print("wdxp_step7_manifest: 8 XP pairs, 85 imports, 13 profiles, 0 default losses")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    args = parser.parse_args()
    selftest(args.write, args.imports)
