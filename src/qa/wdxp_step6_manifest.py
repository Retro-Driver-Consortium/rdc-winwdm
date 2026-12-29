"""Check the dispatcher providers and compare step 6 to the prior imports.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import defaultdict
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_manifest import DATA, LIB_MODULE, PROFILES, ROOT
from wdxp_step2_manifest import check_allowlist, rows, verify
from wdxp_step3_manifest import image_comparison, output, providers
from wdxp_step4_manifest import default, option, original
from xp_surface import USABLE, mkw120stub, native_cover, source_tables, wdm
import wkw120list

HAL, KERNEL = "hal.dll", "ntoskrnl.exe"
CPU = KERNEL, "ExfInterlockedCompareExchange64"
DEC = KERNEL, "Exfi386InterlockedDecrementLong"
MUTEX = KERNEL, "KeReadStateMutex"
MUTEX_WAIT = KERNEL, "KeWaitForMutexObject"
TARGET = KERNEL, "KeSetTargetProcessorDpc"
IMPORTANCE = KERNEL, "KeSetImportanceDpc"
VMM_HAL = {"KeAcquireSpinLock", "KeReleaseSpinLock"}
SUPPLEMENT = {(HAL, name) for name in VMM_HAL | {"KeRaiseIrqlToDpcLevel"}} | {
    CPU, DEC, (KERNEL, "InterlockedExchangeAdd"), MUTEX, MUTEX_WAIT,
}
PAIRS = sorted({
    CPU, DEC, TARGET, IMPORTANCE,
    (HAL, "ExTryToAcquireFastMutex"), (HAL, "KeRaiseIrqlToDpcLevel"),
    *((HAL, name) for name in VMM_HAL),
    *((KERNEL, name) for name in (
        "ExInterlockedFlushSList", "InterlockedExchangeAdd", "KePulseEvent",
        "KeQueryActiveProcessors", "KeReadStateMutex", "KeSetBasePriorityThread",
    )),
})


def read(source):
    return (ROOT / "src" / source).read_text(encoding="ascii")


def check_importance_fallback(path):
    tables = source_tables([path], wdm.HOST_KINDS)
    assert IMPORTANCE[1] in tables["WhKernelFallback3"], "missing default NT DPC importance fallback"


def capabilities(audit):
    native = native_cover(PAIRS, first_edition_later=False)
    detectors = wkw120list.names()
    for pair in SUPPLEMENT:
        detector, = [d for d in detectors if (d["module"], d["name"]) == pair]
        assert detector["flags"] == (
            wkw120list.W120_XP_EXTRA
            | (wkw120list.W120_CX8 if pair == CPU else 0)
            | (wkw120list.W120_HELD | wkw120list.W120_REFUSED if pair == MUTEX else 0)
        )
        assert detector["library"] == "WKW120.SYS" and detector["detect"] > 127
    loader = read("kernel/vxd_loader.c")
    host = read("host/hexport.c")
    assert 'return WkPlat31IsWindows95() && !halModule ? WkVxdXpCompareExchange64() : NULL;' in loader
    assert 'if (same(name, "KeSetTargetProcessorDpc"))' in read("kernel/vxd_sched.c")
    check_importance_fallback(ROOT / "src/host/hkernel2.c")
    assert host.index('real("ntoskrnl.exe", name, usbdTable)') < host.index('lookup(WhKernelFallback3, name)')
    assert 'return WhXpCompareExchange64();' in host
    assert host.index('real("ntoskrnl.exe", name, usbdTable)') < host.index('"Exfi386InterlockedDecrementLong") && WhNtVersion == 0x0310')
    assert host.index('lookup(WhEarlyContiguousOverride, name)') < host.index('real("ntoskrnl.exe", name, usbdTable)')
    assert 'return WkW120HasCx8() ?' in read("kernel/wkw120.c")
    assert 'if (!hasCx8 || !hasCx8()) states[e].Present[k] = WK_UNKNOWN;' in read("kernel/wkw120vxd.c")
    assert 'return equal(module, "ntoskrnl.exe", 1) ? Wk120SupplementRoutine(&u) : NULL;' in read("w120/wkw120stub.c")
    assert CPU[1] not in mkw120stub.supplement_names(mkw120stub.NATIVE)

    after = {}
    for pair in PAIRS:
        old = original(audit, pair)
        vmm, nt = old[0], list(old[2:6])
        if pair in {CPU, DEC} or pair[1] in VMM_HAL:
            vmm = "exact"
        if pair == TARGET:
            vmm = "legacy-partial"
        if pair[1] in {"KePulseEvent", "KeSetImportanceDpc"}:
            vmm = "hosted-pending"
        if pair[1] in {"KeQueryActiveProcessors", "ExInterlockedFlushSList"}:
            nt = ["hosted-pending"] * 4
        if pair == CPU:
            nt = ["exact"] * 4
        elif pair == DEC:
            nt[0] = "exact"
        elif pair == IMPORTANCE:
            nt[:2] = ["legacy-partial"] * 2
        later = [native[p][pair] for p in PROFILES[6:]]
        if pair == MUTEX:
            assert later[:3] == ["missing"] * 3
            # Keep the historical step 6 receipt. Record 0090 (the 98-family mutex state) supersedes it.
            later[:3] = ["exact"] * 3
        if pair == CPU:
            later[3:] = ["exact"] * 4     # scoped stub lookup, gated by CX8
        states = (vmm,) * 2 + tuple(nt) + tuple(
            "held" if status == "missing" else status for status in later
        )
        for profile, baseline, current in zip(PROFILES, old, states):
            assert not default(baseline) or default(current), (profile, pair)
        after[pair] = states
    return after


def compare(audit, after, write):
    baseline = {pair: original(audit, pair) for pair in audit}
    previous = baseline.copy()
    for step in (1, 2, 4, 5):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            previous[row["module"], row["name"]] = tuple(row[p] for p in PROFILES)
    current = previous | after
    imports = defaultdict(set)
    for pair in audit:
        for image in audit[pair]["drivers"].split("|"):
            imports[image].add(pair)
    detail, images = [], []
    for i, p in enumerate(PROFILES):
        for image, pairs in sorted(imports.items()):
            affected = sorted(pairs & after.keys())
            if not affected:
                continue
            for pair in affected:
                providers = tuple(states[pair][i] for states in (baseline, previous, current))
                detail.append((p, image, *pair, *providers, *map(default, providers), option(providers[-1])))
            bounds = tuple(int(all(default(states[pair][i]) for pair in pairs))
                           for states in (baseline, previous, current))
            options = tuple(int(all(option(states[pair][i]) for pair in pairs))
                            for states in (previous, current))
            changed = "|".join(name for mod, name in affected if previous[mod, name][i] != current[mod, name][i])
            images.append((p, image, *bounds, *options, changed))
    assert len(detail) == 62 * len(PROFILES)
    losses = [(p, image) for p, image, old, prior, now, *_ in images if (old or prior) and not now]
    assert not losses, losses
    verify(DATA / "xp-step6-comparison.csv", output((
        "profile", "image", "module", "name", "original provider", "previous provider",
        "current provider", "original default", "previous default", "current default",
        "current option",
    ), detail), write)
    verify(DATA / "xp-step6-images.csv", output((
        "profile", "image", "original default", "previous default", "current default",
        "previous option", "current option", "step 6 pairs changed",
    ), images), write)


def selftest(write=False, imports=None):
    audit = {(LIB_MODULE[row["library"]], row["name"]): row for row in rows("xp-surface.csv")
             if row["class"] == USABLE and row["drivers"]}
    assert len(audit) == 148 and len(PAIRS) == 14
    assert set(PAIRS).isdisjoint((row["Module"].lower(), row["Name"]) for row in rows("wdm120-state.csv"))
    after = capabilities(audit)
    check_allowlist("wwxpcx8", (CPU, (KERNEL, "DbgPrint")))
    check_allowlist("wwxpdpc", (
        (HAL, "KeRaiseIrqlToDpcLevel"), (HAL, "KfLowerIrql"),
        *((KERNEL, name) for name in ("DbgPrint", "IoCreateDevice", "IoDeleteDevice",
                                      "KeInitializeDpc", "KeInsertQueueDpc",
                                      "KeQueryActiveProcessors", "KeRemoveQueueDpc")),
        IMPORTANCE, TARGET,
    ))
    check_allowlist("wwxpdsp", (
        *((HAL, name) for name in VMM_HAL | {"KeGetCurrentIrql", "KeRaiseIrqlToDpcLevel", "KfLowerIrql"}),
        DEC, *((KERNEL, name) for name in ("DbgPrint", "InterlockedExchangeAdd", "KeInitializeMutex",
                                          "KeReadStateMutex")),
    ))
    verify(DATA / "xp-step6-capabilities.csv", output(
        ("module", "name", *PROFILES), ((*pair, *after[pair]) for pair in PAIRS),
    ), write)
    compare(audit, after, write)
    print("wdxp_step6_manifest: 14 XP pairs, 62 imports, 13 profiles, 0 default losses")
    if imports:
        _, baseline, previous = providers()
        current = previous | after
        candidate = {(profile, pair): states[i] for pair, states in current.items()
                     for i, profile in enumerate(PROFILES)}
        verify(DATA / "xp-step6-full.csv", image_comparison(imports, audit, baseline, previous, candidate), write)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    args = parser.parse_args()
    selftest(args.write, args.imports)
