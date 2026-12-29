"""Account for the 23 Step 11 pairs and compare both default baselines.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter
from pathlib import Path

from wdxp_step1_manifest import DATA, PROFILES, ROOT
from wdxp_step2_manifest import check_allowlist, normalize, rows, verify
from wdxp_step3_manifest import output, providers
from wdxp_step4_manifest import default, option
from wdxp_step8_manifest import KERNEL, audited_imports, full_imports, source
from xp_surface import host_resolve, native_cover, wdm
import wkw120list

RAISE = {"ExRaiseAccessViolation", "ExRaiseDatatypeMisalignment"}
DISK_LEGACY = {"IoReadPartitionTable", "IoSetPartitionInformation"}
DISK = DISK_LEGACY | {
    "HalExamineMBR", "IoCreateDisk", "IoGetBootDiskInformation", "IoReadDiskSignature",
    "IoReadPartitionTableEx", "IoSetPartitionInformationEx", "IoSetSystemPartition",
    "IoVerifyPartitionTable", "IoVolumeDeviceToDosName", "IoWritePartitionTableEx",
    "RtlVolumeDeviceToDosName", "ZwOpenFile",
}
DEBUG = {"DbgBreakPointWithStatus", "DbgPrintEx", "KdDisableDebugger", "KdEnableDebugger", "vDbgPrintEx"}
PAIRS = tuple((KERNEL, name) for name in sorted(DISK | RAISE | DEBUG | {
    "RtlGetCallersAddress", "RtlWalkFrameChain",
}))
PROBES = {
    "wwxpdbg": {"DbgPrintEx", "vDbgPrintEx"},
    "wwxpdsk": {"ExFreePool", "IoGetDeviceObjectPointer", "IoReadPartitionTable",
                "ObfDereferenceObject", "RtlInitUnicodeString"},
    "wwxpdsx": {"IoReadPartitionTableEx"},
    "wwxpfil": {"ZwOpenFile", "ZwCreateFile", "ZwClose", "ZwReadFile", "ZwWriteFile", "RtlInitUnicodeString",
                "PsCreateSystemThread", "PsTerminateSystemThread", "IoCreateDevice"},
    "wwxpseh": RAISE | {"_except_handler3"},
    "wwxpvol": {"IoVolumeDeviceToDosName", "RtlVolumeDeviceToDosName",
                "IoGetDeviceObjectPointer", "ObfDereferenceObject", "ExFreePool",
                "RtlInitUnicodeString", "RtlEqualUnicodeString"},
}


def check_paths():
    names = {name for _, name in PAIRS}
    for opted in (False, True):
        assert wdm.vmm_names(opted=opted) & names == {"DbgPrintEx"}
        # Record 0097 withdrew the synthetic status-bearing logger; NT 3.1 to
        # 3.51 now get a real breakpoint with the status in EAX.
        # Record 0090: the NT host writes IoSetSystemPartition's value itself.
        assert wdm.host_names(opted=opted) & names == DEBUG | {"IoSetSystemPartition"}
    loader = source("kernel/vxd_loader.c")
    assert '''            if (optedIn && same(name, "RtlWalkFrameChain") && WkSehNarrowed())
                return (PVOID)WkVxdXpWalkFrameChain;
            if (same(name, "RtlGetCallersAddress")) return (PVOID)WkVxdXpCallersAddress;
        }
        if (WkPlat31IsWindows95() && !halModule) {
            a = WkRtlXpApproximateLookup(name, optedIn);
            if (a) return a;
            if (optedIn) {
                a = WkVxdXpRaiseLookup(name, same);
                if (a) return a;
                if (same(name, "ZwOpenFile")) return WkVxdXpOpenFile();
                a = WkVxdXpDebugLookup(name, same);
                if (a) return a;
            }
            /* The filtered print of record 0108, as DbgPrintEx is bound. */
            if (same(name, "vDbgPrintEx")) return WkVxdXpDebugLookup(name, same);
        }''' in loader
    seh = source("kernel/vxd_sehx.c")
    assert 'if (!WkSehBlock || !WkSehSelector) return NULL;' in seh
    for name in RAISE:
        assert f'if (same(name, "{name}")) return (PVOID)Wk{name};' in seh
    host = source("host/hexport.c")
    assert host.index('real("ntoskrnl.exe", name, usbdTable)') < host.index('if ((p = WhXpRaiseLookup(name)))') < host.index('if (!level600 && approximate && (p = lookup(approximate, name)))')
    assert 'return address && WhSystemRoutine("ExRaiseStatus") ? address : NULL;' in source("host/hkernel2.c")
    rows = [r for r in wkw120list.names() if r["name"] in names]
    detectors = {r["name"]: (r["module"], r["flags"]) for r in rows}
    assert len(rows) == len(detectors), "a detector name is listed twice"
    assert detectors == {
        "ZwOpenFile": (KERNEL, wkw120list.W120_XP_EXTRA),
        "DbgPrintEx": (KERNEL, wkw120list.W120_XP_EXTRA),
        "vDbgPrintEx": (KERNEL, wkw120list.W120_XP_EXTRA),
        "RtlGetCallersAddress": (KERNEL, wkw120list.W120_XP_EXTRA | wkw120list.W120_SE_LATER),
    }
    stub = source("w120/wkw120stub.c")
    assert '''    if (!address && equal(module, "ntoskrnl.exe", 1) && equal(name, "IoVolumeDeviceToDosName", 0))
        return Wk120SupplementRoutine(&u);''' in stub


def nt_catalogs(directory):
    for system in host_resolve.SYSTEMS:
        paths = [directory / system / f for f in ("NTOSKRNL.EXE", "HAL.DLL")]
        yield set.union(*(host_resolve.pe_exports(
            p if p.is_file() else p.with_name(p.name.lower())) for p in paths))


def capabilities(original, nt_dir):
    check_paths()
    native = native_cover(PAIRS, first_edition_later=False)
    nt = list(nt_catalogs(nt_dir)) if nt_dir else None
    for pair in PAIRS:
        _, name = pair
        old = original[pair]
        if nt is not None:
            for exports, state in zip(nt, old[2:6]):
                assert (name in exports) == (state == "system"), (pair, state)
            if name in RAISE:
                assert all("ExRaiseStatus" in exports for exports in nt[:2])
        vmm = ("opt-in-partial" if name in RAISE | {"ZwOpenFile", "vDbgPrintEx"} else old[0])
        hosted = tuple("opt-in-partial" if name in RAISE and value == "held" else value
                       for value in old[2:6])
        later = [normalize(native[p][pair]) for p in PROFILES[6:]]
        if name == "RtlGetCallersAddress":
            later[1:3] = ["held"] * 2  # The default supplement landed after this checkpoint.
        if name == "ZwOpenFile":
            assert later[:3] == ["exact"] * 3
        if name == "IoVolumeDeviceToDosName":
            assert later[3:] == ["held"] * 4
            assert all(native[p][KERNEL, "RtlVolumeDeviceToDosName"] == "system" for p in PROFILES[9:])
            later[3:] = ["exact"] * 4
        if name in DISK_LEGACY:
            catalogs = ROOT / "scripts/imports/systems"
            for catalog in ("w2k-rtm", "w2k-sp1", "w2k-sp3", "w2k-sp4"):
                assert name in (catalogs / catalog / "hal.exp").read_text(encoding="ascii").splitlines()
            later[3:] = ["system"] * 4
        yield pair, (vmm, vmm, *hosted, *later)


PAIR_COLUMNS = (
    "profile", "image", "module", "name", "original provider", "previous provider",
    "current provider", "original default", "previous default", "current default",
    "current option",
)
IMAGE_COLUMNS = (
    "profile", "image", "original default", "previous default", "current default",
    "previous option", "current option", "step 11 pairs changed",
)


def compare(imports, matrices, detail=False):
    original, previous, current = matrices
    assert original.keys() == previous.keys() == current.keys()
    pairs_out, images = [], []
    for i, profile in enumerate(PROFILES):
        # Monotonicity over all 614 pairs also covers images outside the audit.
        for pair in current:
            assert not any(default(m[pair][i]) for m in matrices[:2]) or default(current[pair][i]), (profile, pair)
        for image, pairs in sorted(imports.items()):
            states = tuple(tuple(m[pair][i] for pair in pairs) for m in matrices)
            bounds = tuple(int(all(map(default, s))) for s in states)
            assert not (bounds[0] or bounds[1]) or bounds[2], (profile, image)
            affected = sorted(pairs.intersection(PAIRS))
            if affected:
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
    for step in (1, 2, 4, 5, 6, 7, 8, 9, 10):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            pair = row["module"], row["name"]
            assert pair not in PAIRS, (step, pair)
            if pair in previous:
                previous[pair] = tuple(row[p] for p in PROFILES)
    assert len(PAIRS) == 23 and sum(int(audit[pair]["demand count"]) for pair in PAIRS) == 72
    after = dict(capabilities(original, nt_exports))
    current = previous | after
    matrices = original, previous, current
    for probe, names in PROBES.items():
        check_allowlist(probe, [(KERNEL, name) for name in names | {"DbgPrint"}],
                        source="wwxpdsk" if probe == "wwxpdsx" else None)
    detail, images = compare(audited_imports(audit), matrices, detail=True)
    assert len(detail) == 72 * len(PROFILES)
    verify(DATA / "xp-step11-capabilities.csv", output(
        ("module", "name", *PROFILES), ((*pair, *after[pair]) for pair in PAIRS)), write)
    verify(DATA / "xp-step11-comparison.csv", output(PAIR_COLUMNS, detail), write)
    verify(DATA / "xp-step11-images.csv", output(IMAGE_COLUMNS, images), write)
    if imports:
        _, full = compare(full_imports(imports, audit, previous), matrices)
        verify(DATA / "xp-step11-full.csv", output(IMAGE_COLUMNS, full), write)
    for i, profile in enumerate(PROFILES):
        tally = Counter(after[pair][i] for pair in PAIRS)
        print(f"{profile}: {tally['exact']} exact, {tally['system']} native, "
              f"{tally['legacy-partial']} retained partial, {tally['opt-in-partial']} opt-in, "
              f"{tally['held']} held, 0 default losses (original / previous)")
    print("wdxp_step11_manifest: 23 pairs, 72 image imports, 13 profiles, 0 default losses")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    parser.add_argument("--nt-exports", type=Path)
    args = parser.parse_args()
    selftest(args.write, args.imports, args.nt_exports)
