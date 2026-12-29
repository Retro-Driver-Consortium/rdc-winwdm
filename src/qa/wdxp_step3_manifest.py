"""Recount the step 3 candidates and project default-binding losses.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
import io
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_manifest import DATA, LIB_MODULE, PROFILES
from wdxp_step2_manifest import FLOOR, REGISTRY, normalize, rows, verify
from wdxp_step4_manifest import default, option, original
from xp_surface import USABLE, native_cover, wdm
from wkw120list import REFUSED_98, RESERVED_MAPPING_98

HASH = ("ntoskrnl.exe", "RtlHashUnicodeString")
ADVANCE = ("ntoskrnl.exe", "MmAdvanceMdl")
RESERVED_MAPPINGS = frozenset(("ntoskrnl.exe", name) for name in (
    "MmAllocateMappingAddress", "MmFreeMappingAddress",
    "MmMapLockedPagesWithReservedMapping", "MmUnmapReservedMapping"))
GATE_RECEIPT = "xp-step3-gate-capabilities.csv"
GATED = frozenset(profile for profile in PROFILES if profile.startswith("2000 "))


def gate_capabilities(before):
    """The qualified native hash and the adopted-only default withdrawal."""
    return {
        HASH: tuple("exact" if profile.startswith(("NT ", "2000 ")) else state
                    for profile, state in zip(PROFILES, before[HASH])),
        ADVANCE: tuple("opt-in-partial" if profile in GATED else state
                       for profile, state in zip(PROFILES, before[ADVANCE])),
    }


IMPORTS_SHA256 = "254f392b980a475838364b31587529290a4686f4a2197393aeb760465b9c711c"
VMM_REPORTS = {"IoReportResourceUsage", "IoReportResourceForDetection"}
KEEP = {"HalGetBusData", "HalSetBusDataByOffset"}
VMM_HELD = {"HalGetInterruptVector", "HalTranslateBusAddress", "IoSetHardErrorOrVerifyDevice",
            "PsGetCurrentProcess", "RtlValidRelativeSecurityDescriptor", "RtlValidSecurityDescriptor"}
NT_HELD = {"KdDisableDebugger", "KdEnableDebugger", "DbgBreakPointWithStatus",
           "KeSetImportanceDpc", "KeAreApcsDisabled", "KeRegisterBugCheckCallback",
           "RtlValidRelativeSecurityDescriptor"}
SUPPLEMENT_HELD = {"KeReadStateEvent", "RtlValidRelativeSecurityDescriptor",
                   "RtlValidSecurityDescriptor"}
# These need contract review before the opted-in answer can be decided.
REVIEW = {"KeSetTargetProcessorDpc", "KeAcquireInStackQueuedSpinLock",
          "KeReleaseInStackQueuedSpinLock", "KeAcquireInStackQueuedSpinLockAtDpcLevel",
          "KeReleaseInStackQueuedSpinLockFromDpcLevel", "IoGetInitialStack",
          "IoGetStackLimits", "MmAdvanceMdl", "MmMapLockedPagesSpecifyCache",
          "ObGetObjectSecurity", "ObReleaseObjectSecurity", "RtlDeleteRegistryValue",
          "RtlWriteRegistryValue", "ZwSetInformationFile"}


def floor_providers(historical=False, preflight=False):
    surface = {(r["Module"].lower(), r["Name"]): r for r in rows("wdm120-surface.csv")}
    state = {(r["Module"].lower(), r["Name"]): r for r in rows("wdm120-state.csv")}
    assert len(state) == 466 and state.keys() == surface.keys()
    vmm, vmm_opt = wdm.vmm_names(), wdm.vmm_names(opted=True)
    host, host_opt = wdm.host_names(), wdm.host_names(opted=True)
    # Replay the recorded XP preflight, before record 0083 added the
    # opt-in remove-lock family. native_surface verifies the live sets.
    native = native_cover(state, before_remove_lock_option=True, before_mdl_overrides=True, replacements=False, first_edition_later=False)
    native_state = {(r["Module"].lower(), r["Name"]): r for r in rows("native.csv")}
    result = {}
    for pair, row in state.items():
        name = pair[1]
        vmm_state = (normalize(row["VMM"]) if name in vmm else
                     "opt-in-partial" if name in vmm_opt else "held")
        nt = []
        for i, column in enumerate(("NT 3.1", "NT 3.5", "NT 3.51", "NT 4.0")):
            # The registry wrappers interpose before native resolution; the
            # older file fallback follows it, including on NT 3.1.
            if name in {"RtlDeleteRegistryValue", "RtlWriteRegistryValue"}:
                provider = "legacy-partial"
            elif historical and name in {"DbgBreakPoint", "KeInitializeTimerEx", "KeLeaveCriticalRegion"}:
                # The step 3 gate's receipts predate the withdrawals in 0097.
                provider = "system" if (name == "KeInitializeTimerEx" and i == 3 or
                                        name == "KeLeaveCriticalRegion" and i != 0) else "exact"
            elif preflight and name == "KeInitializeTimerEx" and i != 3:
                # Preserve the historical preflight receipt. The live
                # binding is audited by host_resolve and record 0107.
                provider = "held"
            elif surface[pair][column] == "system":
                provider = "system"
            elif name == "KeAreApcsDisabled" and i == 0:
                provider = "held"
            elif pair == HASH:
                # The preflight predates the native fold on the NT hosts.
                provider = "legacy-partial"
            elif name in host:
                provider = normalize(row["Host"])
            else:
                provider = "opt-in-partial" if name in host_opt else "held"
            nt.append(provider)
        later = []
        for profile in PROFILES[6:]:
            provider = native[profile][pair]
            family = "2000" if profile.startswith("2000") else "ME" if profile == "Me" else profile
            inventory = native_state.get(pair, {})
            # The preflight predates the 2000 gate and its native hash.
            if family == "2000" and name in {"MmAdvanceMdl", "RtlHashUnicodeString"}:
                provider = "legacy-partial"
            elif family != "2000" and name == "IoReportTargetDeviceChangeAsynchronous":
                # This historical preflight counted the worker as exact.
                provider = "exact"
            elif profile in ("98 SE", "Me") and name in {"ObGetObjectSecurity", "ObReleaseObjectSecurity"}:
                # Preserve the preflight receipt, which predates the descriptor-free binding.
                provider = "opt-in-partial"
            elif profile in ("98 FE", "98 SE", "Me") and name in RESERVED_MAPPING_98:
                # The preflight predates publication of the 98-family remap.
                provider = "held"
            elif provider == "partial":
                provider = ("legacy-partial" if inventory["State " + family] == "partial"
                            else "opt-in-partial")
            elif provider == "missing" and family != "2000" and name in REFUSED_98:
                provider = "held"
            later.append(normalize(provider))
        result[pair] = (vmm_state,) * 2 + tuple(nt + later)
    return result


def providers(historical=False):
    audit = {(LIB_MODULE[r["library"]], r["name"]): r for r in rows("xp-surface.csv")
             if r["class"] == USABLE and r["drivers"]}
    assert len(audit) == 148
    base = {pair: original(audit, pair) for pair in audit}
    floor = floor_providers(historical=historical, preflight=True)
    assert not (base.keys() & floor.keys())
    previous = {**base, **floor}
    base.update(floor)
    base[REGISTRY] = (
        ("exact",) * 2 + ("legacy-partial",) * 4 + ("system",) * 7
    )
    for step in (1, 2, 4, 5):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            pair = row["module"], row["name"]
            if pair in previous:
                previous[pair] = tuple(row[profile] for profile in PROFILES)
    return audit, base, previous


def projected(pair, index, before):
    if before != "legacy-partial":
        return before
    name = pair[1]
    held = VMM_HELD if index < 2 else NT_HELD if index < 6 else SUPPLEMENT_HELD
    if name in held:
        return "held"
    if name in REVIEW:
        return "review"
    return "opt-in-partial"


def output(columns, entries):
    stream = io.StringIO()
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow(columns)
    writer.writerows(entries)
    return stream.getvalue()


def capabilities(audit, base, previous):
    projected_states = {}
    entries = []
    for i, profile in enumerate(PROFILES):
        for pair, states in sorted(previous.items()):
            before = states[i]
            candidate = projected(pair, i, before)
            projected_states[profile, pair] = candidate
            if (pair in audit or pair in FLOOR or before in {"legacy-partial", "opt-in-partial"} or
                    profile.startswith("NT ") and pair in RESERVED_MAPPINGS):
                entries.append(("XP extra" if pair in audit else "466", profile, *pair,
                                base[pair][i], before, candidate, default(base[pair][i]),
                                default(before), default(candidate),
                                "pending" if candidate == "review" else option(candidate)))
    return projected_states, output(
        ("surface", "profile", "module", "name", "baseline provider", "previous provider",
         "projected provider", "baseline default", "previous default", "projected default",
         "projected option"), entries)


def image_comparison(path, audit, base, previous, candidate):
    assert hashlib.sha256(path.read_bytes()).hexdigest() == IMPORTS_SHA256, path
    imports = defaultdict(set)
    with path.open(encoding="ascii", newline="") as file:
        for row in csv.DictReader(file):
            pair = row["module"], row["name"]
            if pair in previous:
                images = row["drivers"].split("|")
                assert len(images) == int(row["demand count"])
                if pair in audit:
                    assert images == audit[pair]["drivers"].split("|"), pair
                for image in images:
                    imports[image].add(pair)
    losses = Counter()
    entries = []
    for i, profile in enumerate(PROFILES):
        for image, pairs in sorted(imports.items()):
            removed = sorted(p for p in pairs if default(previous[p][i]) and not default(candidate[profile, p]))
            if not removed:
                continue
            baseline = all(default(base[p][i]) for p in pairs)
            prior = all(default(previous[p][i]) for p in pairs)
            losses[profile, "baseline"] += baseline
            losses[profile, "previous"] += prior
            states = {candidate[profile, p] for p in pairs}
            opted = 0 if "held" in states else "pending" if "review" in states else 1
            entries.append((profile, image, int(baseline), int(prior), 0, opted,
                            "|".join("!".join(p) for p in removed),
                            "|".join("!".join(p) for p in sorted(pairs) if not default(previous[p][i]))))
    for profile in PROFILES:
        print(f"{profile}: projected default losses baseline {losses[profile, 'baseline']}, "
              f"previous {losses[profile, 'previous']}")
    return output(("profile", "image", "baseline default", "previous default", "projected default",
                   "projected option", "removed default imports", "previous unresolved imports"), entries)


def check_controls(audit, base, previous, candidate):
    tallies = []
    for i, profile in enumerate(PROFILES):
        baseline = sum(base[p][i] == "legacy-partial" for p in audit)
        remaining = sum(previous[p][i] == "legacy-partial" for p in audit)
        floor = sum(previous[p][i] == "legacy-partial" for p in previous.keys() - audit.keys())
        tallies.append((baseline, remaining, floor))
        if i < 2:
            for pair in audit:
                if pair[1] in KEEP | VMM_REPORTS:
                    assert default(candidate[profile, pair]), (profile, pair)
        assert candidate[profile, REGISTRY] in {"exact", "system"}
        if 4 <= i <= 5:
            assert candidate[profile, ("ntoskrnl.exe", "KeSetImportanceDpc")] == "system"
        if i == 5:
            assert candidate[profile, ("ntoskrnl.exe", "DbgBreakPointWithStatus")] == "system"
    assert [t[:2] for t in tallies] == (
        [(15, 11)] * 2 + [(12, 12)] * 2 + [(11, 11), (10, 10)] + [(0, 0)] * 7
    )
    return tallies


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?", default="selftest")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    args = parser.parse_args()
    if args.write and not args.imports:
        parser.error("--write requires --imports")
    audit, base, previous = providers()
    candidate, text = capabilities(audit, base, previous)
    for profile, tally in zip(PROFILES, check_controls(audit, base, previous, candidate)):
        print(f"{profile}: XP baseline {tally[0]}, XP remaining {tally[1]}, 466 remaining {tally[2]}")
    verify(DATA / "xp-step3-capabilities.csv", text, args.write)
    if args.imports:
        comparison = image_comparison(args.imports, audit, base, previous, candidate)
        verify(DATA / "xp-step3-comparison.csv", comparison, args.write)
    print("wdxp_step3_manifest: 0 new XP pairs, 13 profiles, preflight only")


if __name__ == "__main__":
    main()
