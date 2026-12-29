"""Audit the step 3 gate against both default sets, per image and profile.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step2_manifest import check_allowlist
from wdxp_step3_manifest import (
    ADVANCE, GATED, GATE_RECEIPT, HASH, IMPORTS_SHA256, gate_capabilities, output, providers,
)
from xp_surface import mkw120stub, native_cover, nt_cover
from wdxp_step4_manifest import REPORTS, default, option
from wdxp_step10_manifest import CELLS, TABLE
from wdxp_step13_manifest import (
    CONTROLLERS, CRITICAL, DATA, FAMILY98, IMPORT_RECEIPT, PROFILES, TARGET_CHANGE, binding_condition,
    blocker, class_imports, controller_imports, recorded_imports, ROOT, matrix, verify,
)

PCI = {("hal.dll", "HalGetBusData"), ("hal.dll", "HalSetBusDataByOffset")}
XP_PROTECTED = {
    "loose/usbstor.sys", "loose/usb8023.sys", "SP3/ks.sys",
    "SP3/portcls.sys", "SP3/stream.sys",
}
REGISTRY = "ntoskrnl.exe", "RtlQueryRegistryValues"
HAL_TABLE = "ntoskrnl.exe", TABLE
NEEDED = {
    "CmRegisterCallback": "Registry callback delivery, veto, and unregister rundown",
    "CmUnRegisterCallback": "Registry callback delivery, veto, and unregister rundown",
    "ExAllocatePoolWithTagPriority": "XP pool-priority policy and allocation accounting",
    "ExIsProcessorFeaturePresent": "Verified per-feature processor and OS support",
    "HalDispatchTable": "A typed XP-compatible HAL dispatch table, with callable slots and verified native address and layout",
    "IoGetInitialStack": "The calling thread's actual kernel stack base",
    "IoGetStackLimits": "The calling thread's actual low and high kernel stack bounds",
    "KeAreApcsDisabled": "The calling thread's actual APC disable state",
    "KeQueryRuntimeThread": "Native per-thread kernel and user runtime accounting",
    "KeReadStateEvent": "A non-consuming dispatcher event state read",
    "KeRegisterBugCheckCallback": "Callback lifetime and invocation on the native bug-check path",
    "KeSetImportanceDpc": "Native DPC priority and queue placement",
    "KeSetTargetProcessorDpc": "DPC target selection with the XP processor contract",
    "MmAdvanceMdl": "MDL advancement with page ownership and release preserved",
    "MmGetSystemRoutineAddress": "Module-correct static and dynamic resolution of the same qualified exports",
    "MmHighestUserAddress": "Verified typed address-limit cell for the running system",
    "MmMapLockedPagesSpecifyCache": "XP mapping address, cache and failure policy with paired unmap",
    "ObGetObjectSecurity": "Native descriptor reference and matching release ownership",
    "ObReleaseObjectSecurity": "Native descriptor reference and matching release ownership",
    "RtlDeleteRegistryValue": "Full XP registry root, access and status semantics",
    "RtlWriteRegistryValue": "Full XP registry root, access and status semantics",
    "RtlHashUnicodeString": "Full XP Unicode case folding and hash semantics",
    "RtlValidRelativeSecurityDescriptor": "Complete XP bounds and required-field validation",
    "RtlValidSecurityDescriptor": "Complete XP security descriptor validation",
    "ZwSetInformationFile": "Native file class, handle, status and completion semantics",
}


def read_audit(path, pairs):
    data = path.read_bytes()
    assert hashlib.sha256(data).hexdigest() == IMPORTS_SHA256, path
    imports = defaultdict(set)
    for row in csv.DictReader(data.decode("ascii").splitlines()):
        pair = row["module"], row["name"]
        images = row["drivers"].split("|") if row["drivers"] else []
        assert len(images) == int(row["demand count"]), pair
        for image in images:
            if pair in pairs:
                imports[image].add(pair)
            else:
                imports.setdefault(image, set())
    return imports


def verify_coverage(imports, audit, previous):
    classes = class_imports(previous)
    assert classes.keys() <= imports.keys()
    assert all(imports[image] == pairs for image, pairs in classes.items())
    assert XP_PROTECTED <= imports.keys()
    for name in CONTROLLERS:
        assert imports["RDC USB/" + name]
    assert PCI <= imports["RDC USB/rdcuehci.sys"]
    assert ("hal.dll", "HalGetBusData") in imports["RDC USB/rdcuxhci.sys"]
    demand = defaultdict(set)
    for image, pairs in imports.items():
        assert pairs <= previous.keys(), image
        if image.split("/", 1)[0] in {"DRIVER", "SP3", "loose"}:
            for pair in pairs & audit.keys():
                demand[pair].add(image)
    for pair, row in audit.items():
        assert demand[pair] == set(row["drivers"].split("|")), pair


def names(pairs):
    return "|".join("!".join(pair) for pair in sorted(pairs))


def single_import(states, pair, opted):
    bound = (option if opted else default)(states[pair])
    return (states[pair], "") if bound else (None, "!".join(pair))


def check_modes(before, after, moved):
    for pair, state in before.items():
        refusal = None, "!".join(pair)
        if pair in moved:
            assert single_import(after, pair, False) == refusal, (pair, "default")
            assert single_import(after, pair, True) == ("opt-in-partial", ""), (pair, "opted")
        else:
            for opted in (False, True):
                assert single_import(after, pair, opted) == single_import(before, pair, opted), (
                    pair, "provider", opted)


def projection(profile, before, retained=()):
    protected = set(retained)
    if profile.startswith("95 "):
        protected.update(PCI)
    # Hosted-pending rows still need qualification. Include their withdrawal
    # as a conservative case, with the two explicit PCI exceptions.
    moved = {pair for pair, state in before.items()
             if state in {"legacy-partial", "hosted-pending"} and pair not in protected}
    after = before | dict.fromkeys(moved, "opt-in-partial")
    check_modes(before, after, moved)
    return after, moved


def loss_flags(baseline_default, previous_default, current_default):
    return int(baseline_default and not current_default), int(previous_default and not current_default)


def can_gate(losses, *, coverage_complete):
    return coverage_complete and not any(losses)


def binding_receipt(previous, nt_exports=None, stub=None):
    capabilities = gate_capabilities(previous)
    for probe, pair in (("wwxpgth", HASH), ("wwxpgtm", ADVANCE)):
        check_allowlist(probe, [pair, ("ntoskrnl.exe", "DbgPrint")], source="wwxpgt")
    native = native_cover((HASH, ADVANCE), first_edition_later=False)
    for profile, coverage in native.items():
        if profile in GATED:
            assert coverage == {HASH: "exact", ADVANCE: "partial"}, (profile, coverage)
    if nt_exports:
        assert all(row[HASH] == "exact" for row in nt_cover((HASH,), nt_exports).values())
        import host_resolve
        for system in host_resolve.SYSTEMS:
            kernel, = [p for p in (nt_exports / system).iterdir() if p.name.lower() == "ntoskrnl.exe"]
            assert "RtlUpcaseUnicodeChar" in host_resolve.pe_exports(kernel), system
    native_name = "RtlUpcaseUnicodeChar"
    for catalog in mkw120stub.RELEASES_2000:
        exports = (mkw120stub.CATALOGS / catalog / "ntoskrnl.exp").read_text(encoding="ascii").splitlines()
        assert native_name in exports and ADVANCE[1] not in exports and HASH[1] not in exports, catalog
    assert HASH[1] in mkw120stub.supplement_names(mkw120stub.NATIVE)
    assert ADVANCE[1] in mkw120stub.option_names(mkw120stub.NATIVE)
    assert ADVANCE[1] not in mkw120stub.OVERRIDE_NAMES
    if stub is None:
        stub = ROOT / "src/w120/wkw120stubsys.c"
    tables = stub.read_text(encoding="ascii")
    for table, names in (
        ("Wk120Overrides", mkw120stub.OVERRIDE_NAMES),
        ("Wk120Supplement", mkw120stub.supplement_names(mkw120stub.NATIVE)),
        ("Wk120Option", mkw120stub.option_names(mkw120stub.NATIVE)),
    ):
        expected = "".join(f'    {{ "{name}", (void *)&{name} }},\n' for name in names)
        assert tables.split(f"const WKPB_ENTRY {table}[] = {{\n")[1].split("};")[0] == expected, table
    source = {
        HASH: "src/kernel/wkw120.c W120_RtlHashUnicodeString; src/host/hkernel2.c rtlHashUnicodeString",
        ADVANCE: "src/installer/mkw120sys.py; src/w120/wkw120stubsys.c Wk120Option; src/kernel/wkw120.c",
    }
    return capabilities, output(("module", "name", *PROFILES, "source"), (
        (*pair, *states, source[pair]) for pair, states in sorted(capabilities.items())))


def compare(imports, audit, baseline, previous):
    # The step 3 receipt counted the target-change worker as a default form.
    previous = previous | {TARGET_CHANGE: baseline[TARGET_CHANGE]}
    effects, candidates, summaries = [], [], []
    for index, profile in enumerate(PROFILES):
        before = {pair: states[index] for pair, states in previous.items()}
        # Step 10 records the older live native data cell as partial
        # because its structure is smaller than XP's. Keep its address.
        native_partial = {pair for pair, states in baseline.items()
                          if pair[1] in CELLS and states[index] == "system"
                          and before[pair] == "legacy-partial"}
        assert native_partial <= {HAL_TABLE}, (profile, native_partial)
        critical = CRITICAL & before.keys() if profile in FAMILY98 else set()
        fingerprint = {pair for pair in critical if before[pair] == "fingerprint-partial"}
        original = {pair for pair, states in baseline.items() if default(states[index])}
        prior = {pair for pair, state in before.items() if default(state)} | fingerprint
        assert original <= prior, (profile, original - prior)
        after, moved = projection(profile, before, native_partial | critical)
        partial = {pair for pair in moved if before[pair] == "legacy-partial"}
        if profile.startswith("95 "):
            assert PCI <= prior and all(after[pair] == "exact" for pair in REPORTS)
        if index < 6:
            assert after[REGISTRY] == "exact"
        if profile in {"95 retail", "95 OSR2", "NT 3.51", "NT 4.0"}:
            applicable = [image for image in imports if image.startswith("WINWDM/")]
            if profile.startswith("95 "):
                applicable.remove("WINWDM/ks.sys")  # the VMM has its own KS build
                applicable.extend("RDC USB/" + name for name in CONTROLLERS)
            else:
                applicable = [image for image in applicable if "/win95-" not in image]
                applicable.append("loose/usbstor.sys")
            applicable.append("loose/usb8023.sys")
            assert all(imports[image] <= prior for image in applicable), profile
        loses_original = loses_prior = conditional_prior = 0
        partial_loses_original = partial_loses_prior = 0
        for image, pairs in sorted(imports.items()):
            protected = image in XP_PROTECTED or image.startswith(("WINWDM/", "RDC USB/"))
            removed = pairs & moved
            condition = binding_condition(profile, pairs)
            if not removed and not protected and not condition:
                continue
            old, prev = pairs <= original, pairs <= prior
            proposed = prev and not removed
            lost_old, lost_prev = loss_flags(old, prev, proposed)
            partial_old, partial_prev = loss_flags(old, prev, prev and not pairs & partial)
            loses_original += lost_old
            loses_prior += lost_prev
            partial_loses_original += partial_old
            partial_loses_prior += partial_prev
            conditional_prior += int(bool(condition) and prev)
            effects.append((profile, image, int(protected), len(pairs), int(old), int(prev),
                            int(proposed), lost_old, lost_prev, names(removed), names(pairs - prior),
                            condition))

        eligible = can_gate((loses_original, loses_prior), coverage_complete=True)
        assert eligible == (profile in GATED), (profile, "reassess the gate")
        if eligible:
            assert moved == {ADVANCE}, (profile, moved)
        applied = after if eligible else before
        applied_default = {pair for pair, state in applied.items() if default(state)}
        if eligible:
            for image in XP_PROTECTED:
                assert imports[image] <= applied_default, (profile, image)
        applied_losses = [loss_flags(pairs <= original, pairs <= prior,
                                    pairs <= applied_default | fingerprint)
                          for pairs in imports.values()]
        loss_old, loss_prev = map(sum, zip(*applied_losses))
        assert loss_old == loss_prev == 0, (profile, loss_old, loss_prev)
        if fingerprint:
            # A mismatch is a pre-existing refusal for these images in both
            # reference sets. Check the remaining images without the pair.
            unmatched_original = original - fingerprint
            unmatched_prior = prior - fingerprint
            assert all(not (pairs <= unmatched_original or pairs <= unmatched_prior)
                       or pairs <= applied_default for pairs in imports.values()), profile
        counts = Counter((pair in audit, before[pair]) for pair in moved)
        summaries.append((profile, int(eligible), len(imports), counts[True, "legacy-partial"],
                          counts[False, "legacy-partial"], counts[True, "hosted-pending"],
                          counts[False, "hosted-pending"], partial_loses_original,
                          partial_loses_prior, loses_original, loses_prior,
                          conditional_prior, sum(before[p] != applied[p] for p in before),
                          loss_old, loss_prev))
        for pair in sorted(moved | native_partial | critical):
            state = before[pair]
            action = ("retain fingerprint gate" if pair in fingerprint else
                      "retain native cell" if pair in native_partial else
                      "retain native APC pair" if pair in critical else "withdraw")
            candidates.append((profile, "XP" if pair in audit else "466", *pair, state,
                               action, applied[pair], NEEDED.get(pair[1]) or blocker(state, pair, profile)))
    return effects, candidates, summaries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--imports", type=Path)
    parser.add_argument("--controllers", type=Path)
    parser.add_argument("--nt-exports", type=Path)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    if (args.imports is None) != (args.controllers is None):
        parser.error("provide --imports and --controllers together")

    audit, baseline, _ = providers(historical=True)
    previous, _, _ = matrix(audit.keys(), nt_exports=args.nt_exports, historical=True)
    if args.imports:
        imports = read_audit(args.imports, previous.keys())
        imports.update(class_imports(previous))
        imports.update(controller_imports(args.controllers, previous))
    else:
        imports = recorded_imports()
    verify_coverage(imports, audit, previous)
    verify(DATA / IMPORT_RECEIPT, output(
        ("image", "tracked imports"), ((image, names(pairs)) for image, pairs in sorted(imports.items()))),
        args.write and args.imports is not None)
    capabilities, receipt = binding_receipt(previous, args.nt_exports)
    verify(DATA / GATE_RECEIPT, receipt, args.write)
    effects, candidates, summaries = compare(imports, audit, baseline, previous | {HASH: capabilities[HASH]})
    verify(DATA / "xp-step3-gate-images.csv", output(
        ("profile", "image", "protected", "tracked imports", "original default", "previous default",
         "projected default", "loss vs original", "loss vs previous", "withdrawn imports",
         "previous unresolved imports", "binding condition"), effects), args.write)
    verify(DATA / "xp-step3-gate-candidates.csv", output(
        ("profile", "surface", "module", "name", "previous provider", "projection", "applied provider",
         "missing exact capability"), candidates), args.write)
    verify(DATA / "xp-step3-gate-profiles.csv", output(
        ("profile", "gated", "images", "XP partial candidates", "466 partial candidates",
         "XP pending candidates", "466 pending candidates", "partial losses vs original",
         "partial losses vs previous", "projected losses vs original",
         "projected losses vs previous", "previous default only if fingerprint matched",
         "rows moved", "applied losses vs original",
         "applied losses vs previous"), summaries), args.write)
    print(f"wdxp_step3_gate_manifest: {len(imports)} images, {len(GATED)} gated profiles, "
          f"{len(PROFILES) - len(GATED)} blocked profiles, {sum(row[-3] for row in summaries)} moved rows, "
          "0 applied default losses against both sets")


if __name__ == "__main__":
    main()
