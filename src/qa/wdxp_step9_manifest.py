"""Compare the ten step 9 bindings against both default baselines.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter
from pathlib import Path

from wdxp_step1_manifest import DATA, PROFILES
from wdxp_step2_manifest import check_allowlist, rows, verify
from wdxp_step3_manifest import output, providers
from wdxp_step4_manifest import default, option
from wdxp_step8_manifest import KERNEL, audited_imports, full_imports, source
from xp_surface import mkw120stub, native_cover, nt_cover, wdm
import wkw120list

ZONES = {"ExInitializeZone", "ExExtendZone"}
REGISTRY = {"RtlCheckRegistryKey", "RtlCreateRegistryKey"}
TIMERS = {"ZwCreateTimer", "ZwSetTimer"}
NORMAL = "IoRegisterDriverReinitialization"
BOOT = "IoRegisterBootDriverReinitialization"
UUID = "ExUuidCreate"
CANCEL = "ZwCancelTimer"
HELD = {BOOT, UUID, CANCEL}
NAMES = ZONES | REGISTRY | TIMERS | HELD | {NORMAL}
PAIRS = tuple((KERNEL, name) for name in sorted(NAMES))
PROBES = {
    "wwxpzon": ZONES,
    "wwxpreg": REGISTRY | {"ZwOpenKey", "ZwDeleteKey", "ZwClose"},
    "wwxpbst": {BOOT, NORMAL},
    "wwxpren": {NORMAL},
    "wwxpuui": {UUID, "KeDelayExecutionThread"},
    "wwxptmr": TIMERS | {"ZwClose"},
    "wwxpcan": TIMERS | {CANCEL, "ZwClose", "ZwWaitForSingleObject"},
}


def capability(original, nt_exports):
    vmm = wdm.vmm_names()
    vmm_opt = wdm.vmm_names(opted=True)
    host = wdm.host_names()
    host_opt = wdm.host_names(opted=True)
    assert NAMES & vmm == NAMES & vmm_opt == ZONES | REGISTRY | {BOOT, NORMAL}
    loader = source("kernel/vxd_loader.c")
    assert 'if (same(name, "ExUuidCreate")) return !halModule ? (PVOID)WkVxd95UuidCreate : NULL;' in loader
    assert NAMES & host == NAMES & host_opt == REGISTRY | {BOOT, NORMAL, UUID}
    nt_source = source("host/hexport.c")
    adapter = nt_source[nt_source.index("if (WhNtVersion == 0x0351) {"):
                        nt_source.index('if ((p = real("ntoskrnl.exe", name, usbdTable)))')]
    assert 'WhSystemRoutine("ZwCreateTimer"))\n                return (PVOID)xpCreateTimer351;' in adapter
    assert 'WhSystemRoutine("ZwSetTimer"))\n                return (PVOID)xpSetTimer351;' in adapter
    assert "approximate" not in adapter
    for backend in ("host/hkernel.c", "kernel/vxd_hio.c"):
        assert "xpQueueReinit(driver, routine, context);" in source(backend)
        assert "xpQueueBootReinit(driver, routine, context);" in source(backend)
    for backend in ("host/hmain.c", "kernel/vxd_pnp.c"):
        assert "XpRunDriverEntry(" in source(backend)
    assert "WkXpRunTestEntry(" in source("kernel/vxd_loader.c")
    for name in ZONES | REGISTRY:
        entry, = [row for row in wkw120list.names() if row["name"] == name]
        assert (entry["module"], entry["library"]) == (KERNEL, "WKW120.SYS")
        assert entry["flags"] == (wkw120list.W120_XP_EXTRA |
                                  (wkw120list.W120_OPTION if name in REGISTRY else 0))
        assert ('{ "' + name + '", (PVOID)wk' + name + ' }' in source("kernel/wkw120.c")
                if name in ZONES else
                f'if (WkW120StrEq(name, "{name}")) return (PVOID)W120_{name};' in source("kernel/wkw120.c"))
    # Record 0090's 98-family ExUuidCreate has its own late detector; this
    # step's receipt keeps its states and step 13 carries the change.
    assert (NAMES - ZONES - REGISTRY) & {row["name"] for row in wkw120list.names()} == {UUID}
    assert UUID in {name for _, name, _, _ in wkw120list.XP98_LATE_FORMS}
    assert not NAMES & (set(mkw120stub.supplement_names(mkw120stub.NATIVE))
                        | set(mkw120stub.option_names(mkw120stub.NATIVE))
                        | set(mkw120stub.OVERRIDE_NAMES))

    native = native_cover(PAIRS, first_edition_later=False)
    nt = nt_cover(PAIRS, nt_exports) if nt_exports else None
    result = {}
    for pair in PAIRS:
        name = pair[1]
        old = original[pair]
        # Step 9 receipts describe the historical qualification checkpoint.
        vmm_state = ("exact" if name in ZONES else "legacy-partial"
                     if name in REGISTRY | {NORMAL} else "held")
        hosted = []
        for i, profile in enumerate(PROFILES[2:6], 2):
            if nt:
                expected = "exact" if name in REGISTRY | {BOOT, NORMAL} else old[i]
                assert nt[profile][pair] == {"held": "missing"}.get(expected, expected), (profile, pair)
            changed = name == NORMAL or (name in TIMERS and profile == "NT 3.51")
            hosted.append("legacy-partial" if changed else "system" if name in REGISTRY else old[i])
        later = tuple(native[profile][pair] for profile in PROFILES[6:])
        expected98 = (("exact", "exact", "system") if name in ZONES else
                      ("partial",) * 3 if name in REGISTRY else ("missing",) * 3)
        assert later == expected98 + ("system",) * 4, (pair, later)
        supplement = tuple({"partial": "opt-in-partial", "missing": "held"}.get(value, value)
                           for value in later[:3])
        result[pair] = (vmm_state,) * 2 + tuple(hosted) + supplement + later[3:]
    return result


def compare(imports, original, previous, current, detail=False):
    pairs_out, images = [], []
    for i, profile in enumerate(PROFILES):
        for pair in current:
            assert all(not default(matrix[pair][i]) or default(current[pair][i])
                       for matrix in (original, previous)), (profile, pair)
        for image, pairs in sorted(imports.items()):
            affected = pairs.intersection(PAIRS)
            matrixes = original, previous, current
            bound = tuple(int(all(default(matrix[pair][i]) for pair in pairs)) for matrix in matrixes)
            assert not (bound[0] or bound[1]) or bound[2], (profile, image)
            if not affected:
                continue
            opted = tuple(int(all(option(matrix[pair][i]) for pair in pairs)) for matrix in (previous, current))
            changed = "|".join(name for module, name in sorted(affected)
                               if previous[module, name][i] != current[module, name][i])
            images.append((profile, image, *bound, *opted, changed))
            if detail:
                for pair in sorted(affected):
                    states = tuple(matrix[pair][i] for matrix in matrixes)
                    pairs_out.append((profile, image, *pair, *states, *map(default, states), option(states[-1])))
    return pairs_out, images


def selftest(write=False, imports=None, nt_exports=None):
    audit, original, previous = providers()
    for step in (1, 2, 4, 5, 6, 7, 8):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            pair = row["module"], row["name"]
            assert pair not in PAIRS, (step, pair)
            if pair in previous:
                previous[pair] = tuple(row[profile] for profile in PROFILES)
    assert len(PAIRS) == 10 and sum(int(audit[pair]["demand count"]) for pair in PAIRS) == 48
    after = capability(original, nt_exports)
    current = previous | after
    for probe, names in PROBES.items():
        check_allowlist(probe, [(KERNEL, name) for name in names | {"DbgPrint"}],
                        source="wwxptmr" if probe == "wwxpcan" else None)

    detail, images = compare(audited_imports(audit), original, previous, current, detail=True)
    assert len(detail) == 48 * len(PROFILES)
    verify(DATA / "xp-step9-capabilities.csv", output(
        ("module", "name", *PROFILES), ((*pair, *after[pair]) for pair in PAIRS),
    ), write)
    verify(DATA / "xp-step9-comparison.csv", output((
        "profile", "image", "module", "name", "original provider", "previous provider",
        "current provider", "original default", "previous default", "current default", "current option",
    ), detail), write)
    columns = ("profile", "image", "original default", "previous default", "current default",
               "previous option", "current option", "step 9 pairs changed")
    verify(DATA / "xp-step9-images.csv", output(columns, images), write)
    if imports:
        _, images = compare(full_imports(imports, audit, previous), original, previous, current)
        verify(DATA / "xp-step9-full.csv", output(columns, images), write)
    for i, profile in enumerate(PROFILES):
        tally = Counter(after[pair][i] for pair in PAIRS)
        print(f"{profile}: {tally['exact']} exact, {tally['system']} native, "
              f"{tally['legacy-partial']} retained partial, {tally['opt-in-partial']} opt-in, "
              f"{tally['held']} held, 0 default losses (original / previous)")
    print("wdxp_step9_manifest: 10 pairs, 48 image imports, 13 profiles, 0 default losses")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    parser.add_argument("--nt-exports", type=Path)
    args = parser.parse_args()
    selftest(args.write, args.imports, args.nt_exports)
