"""Account for step 12 inputs and prove default-binding preservation.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter
from pathlib import Path

from wdxp_step1_manifest import DATA, PROFILES
from wdxp_step2_manifest import check_allowlist, normalize, rows, verify
from wdxp_step3_manifest import output, providers
from wdxp_step4_manifest import default, option
from wdxp_step8_manifest import KERNEL, audited_imports, full_imports, source
from wdxp_step11_manifest import PAIR_COLUMNS, IMAGE_COLUMNS, nt_catalogs
from xp_surface import native_cover, wdm
import wkw120list
import mkw120sys

HAL = "hal.dll"
DMA = {"HalAllocateCommonBuffer", "HalFreeCommonBuffer", "HalGetAdapter",
       "IoFlushAdapterBuffers", "IoFreeAdapterChannel", "IoFreeMapRegisters", "IoMapTransfer"}
CONTROLLERS = {"IoAllocateController", "IoCreateController", "IoDeleteController", "IoFreeController"}
RANGES = {"RtlAddRange", "RtlCopyRangeList", "RtlDeleteOwnersRanges", "RtlDeleteRange",
          "RtlFindRange", "RtlFreeRangeList", "RtlGetFirstRange", "RtlGetNextRange",
          "RtlInitializeRangeList", "RtlInvertRangeList", "RtlIsRangeAvailable"}
MERGE = "RtlMergeRangeLists"
REASONS = {"KeRegisterBugCheckReasonCallback", "KeDeregisterBugCheckReasonCallback"}
PAIRS = tuple(sorted(
    [(HAL, name) for name in DMA | {"HalAllocateCrashDumpRegisters", "HalMakeBeep"}] +
    [(KERNEL, name) for name in RANGES | CONTROLLERS | REASONS | {"KeBugCheck"}]))
PROBES = {"wwxpbug": {"KeBugCheck"}, "wwxprng": RANGES, "wwxprsn": REASONS}
IMAGE_FIELDS = (*IMAGE_COLUMNS[:-1], "step 12 pairs changed")


def landed_ranges():
    names = {name for _, name in PAIRS}
    for opted in (False, True):
        assert wdm.vmm_names(opted=opted) & names == DMA | CONTROLLERS | {"HalMakeBeep", "KeBugCheck"} | RANGES
        assert wdm.host_names(opted=opted) & names == RANGES

    # The 6.00 bindings are approximate. Windows 95 refuses both calls, while
    # hosted NT keeps registration state without dispatching the callback.
    for path, table in (("kernel/wdm600.c", "Wk95ReasonExports"),
                        ("host/hwdm600.c", "WhWdm600Exports")):
        tier = {name for _, export_table, body in wdm.TABLE.findall(source(path))
                if export_table == table for name in wdm.ENTRY.findall(body)}
        assert tier & names == REASONS, (table, tier & names)

    detectors = [row for row in wkw120list.names() if row["name"] in names]
    assert {r["name"] for r in detectors} == RANGES | REASONS | CONTROLLERS | {"HalMakeBeep", "KeBugCheck"}
    assert all(r["module"] == KERNEL and
               r["flags"] == (wkw120list.W120_XP_EXTRA | wkw120list.W120_HELD | wkw120list.W120_REFUSED)
               for r in detectors if r["name"] in REASONS)
    assert all(r["module"] == KERNEL and
               r["flags"] == (wkw120list.W120_XP_EXTRA | wkw120list.W120_RANGE)
               for r in detectors if r["name"] in RANGES)
    controller_detectors = {row["name"] for row in detectors
                            if row["module"] == KERNEL
                            and row["flags"] == (wkw120list.W120_XP_EXTRA | wkw120list.W120_CONTROLLER |
                                                  wkw120list.W120_SE_LATER)}
    assert controller_detectors == CONTROLLERS
    assert [(row["module"], row["flags"]) for row in detectors if row["name"] == "HalMakeBeep"] == [
        (HAL, wkw120list.W120_XP_EXTRA | wkw120list.W120_SE_LATER)]
    bug = next(r for r in detectors if r["name"] == "KeBugCheck")
    assert (bug["name"], bug["module"], bug["flags"]) == (
        "KeBugCheck", KERNEL, wkw120list.W120_XP_EXTRA)
    assert '{ "KeBugCheck", (PVOID)W120_KeBugCheck }' in source("kernel/wkw120.c")

    rows = [row for row in mkw120sys.xp98_rows() if row["Name"] in RANGES]
    assert set(mkw120sys.exports(rows)) == RANGES
    assert all(mkw120sys.kind_of(row["Name"], row["Tree"]) == 0 and row["State 2000"] == "-"
               for row in rows)
    assert MERGE not in wdm.vmm_names(opted=True) | wdm.host_names(opted=True)
    assert MERGE not in {row["name"] for row in wkw120list.names()}
    assert MERGE not in set(mkw120sys.exports(mkw120sys.xp98_rows()))
    # The QEMU readings in wdm-120-98-family.md match XP SP3 on all nine
    # hosted profiles, including the callback and shared/conflict flags.
    return {(KERNEL, name): ("exact",) * 9 + ("system",) * 4 for name in RANGES}


def capabilities(original, nt_dir):
    # The receipts record step 12, when the range imports were held.
    landed_ranges()
    terminal = KERNEL, "KeBugCheckEx"
    native = native_cover((*PAIRS, terminal), first_edition_later=False)
    assert all(native[p][terminal] == "system" for p in PROFILES[6:9])
    nt = list(nt_catalogs(nt_dir)) if nt_dir else None
    for pair in PAIRS:
        _, name = pair
        old = original[pair]
        if nt is not None:
            for exports, state in zip(nt, old[2:6]):
                assert (name in exports) == (state == "system"), (pair, state)
        vmm = "legacy-partial" if name in DMA else old[0]
        later = tuple(normalize(native[p][pair]) for p in PROFILES[6:])
        expected98 = "system" if name in DMA else "exact" if name == "KeBugCheck" else "held"
        expected2000 = "held" if name in REASONS else "system"
        if name in CONTROLLERS | {"HalMakeBeep"}:
            assert later == ("held", "exact", "exact") + ("system",) * 4, (pair, later)
            # Step 12 remains a historical checkpoint.
            later = ("held",) * 3 + ("system",) * 4
        assert later == (expected98,) * 3 + (expected2000,) * 4, (pair, later)
        yield pair, (vmm, vmm, *old[2:6], *later)


def compare(imports, matrices, detail=False):
    original, previous, current = matrices
    assert original.keys() == previous.keys() == current.keys()
    pairs_out, images = [], []
    for i, profile in enumerate(PROFILES):
        for pair in current:
            assert not any(default(m[pair][i]) for m in matrices[:2]) or default(current[pair][i]), (profile, pair)
        for image, pairs in sorted(imports.items()):
            states = tuple(tuple(m[pair][i] for pair in pairs) for m in matrices)
            bounds = tuple(int(all(map(default, s))) for s in states)
            assert not (bounds[0] or bounds[1]) or bounds[2], (profile, image)
            affected = sorted(pairs.intersection(PAIRS))
            if not affected:
                continue
            change = "|".join(name for module, name in affected
                              if previous[module, name][i] != current[module, name][i])
            images.append((profile, image, *bounds,
                           *(int(all(map(option, s))) for s in states[1:]), change))
            if detail:
                for pair in affected:
                    cell = tuple(m[pair][i] for m in matrices)
                    pairs_out.append((profile, image, *pair, *cell, *map(default, cell), option(cell[-1])))
    return pairs_out, images


def selftest(write=False, imports=None, nt_exports=None):
    audit, original, previous = providers()
    for step in (1, 2, *range(4, 12)):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            pair = row["module"], row["name"]
            assert pair not in PAIRS, (step, pair)
            if pair in previous:
                previous[pair] = tuple(row[p] for p in PROFILES)
    assert len(PAIRS) == 27 and sum(int(audit[pair]["demand count"]) for pair in PAIRS) == 70
    after = dict(capabilities(original, nt_exports))
    matrices = original, previous, previous | after
    for probe, names in PROBES.items():
        check_allowlist(probe, [(KERNEL, name) for name in names | {"DbgPrint"}])
    detail, images = compare(audited_imports(audit), matrices, detail=True)
    assert len(detail) == 70 * len(PROFILES)
    verify(DATA / "xp-step12-capabilities.csv", output(
        ("module", "name", *PROFILES), ((*pair, *after[pair]) for pair in PAIRS)), write)
    verify(DATA / "xp-step12-comparison.csv", output(PAIR_COLUMNS, detail), write)
    verify(DATA / "xp-step12-images.csv", output(IMAGE_FIELDS, images), write)
    if imports:
        _, full = compare(full_imports(imports, audit, previous), matrices)
        verify(DATA / "xp-step12-full.csv", output(IMAGE_FIELDS, full), write)
        print(f"wdxp_step12_manifest: {len(full)} profile/image rows with both import surfaces")
    for i, profile in enumerate(PROFILES):
        tally = Counter(after[pair][i] for pair in PAIRS)
        totals = "/".join(str(sum(r[2 + j] for r in images if r[0] == profile)) for j in range(3))
        print(f"{profile}: {tally['exact']} exact, {tally['system']} native, "
              f"{tally['legacy-partial']} retained partial, {tally['opt-in-partial']} opt-in, "
              f"{tally['held']} held, {totals} default images, 0 losses")
    print("wdxp_step12_manifest: 27 pairs, 70 image imports, 13 profiles, 0 default losses")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    parser.add_argument("--nt-exports", type=Path)
    args = parser.parse_args()
    selftest(args.write, args.imports, args.nt_exports)
