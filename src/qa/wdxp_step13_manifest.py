"""Report the landed 0063 bindings and evaluate the final reporting policy.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter
import hashlib
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import wdxp_step1_manifest as step1
import wdxp_step2_manifest as step2
import wdxp_step3_manifest as step3
import wdxp_step4_manifest as step4
import wdxp_step5_manifest as step5
import wdxp_step6_manifest as step6
import wdxp_step7_manifest as step7
import wdxp_step8_manifest as step8
import wdxp_step9_manifest as step9
import wdxp_step10_manifest as step10
import wdxp_step11_manifest as step11
import wdxp_step12_manifest as step12
from wdxp_step1_manifest import DATA, LIB_MODULE, PROFILES, ROOT
from wdxp_step2_manifest import rows, verify
from wdxp_step3_manifest import ADVANCE, GATED, GATE_RECEIPT, floor_providers, gate_capabilities, output, providers
from wdxp_step4_manifest import default, option
from wdxp_step8_manifest import audited_imports, full_imports
from wdxp_step10_manifest import CELLS
from xp_surface import SURFACE, check, check_nt_imports, results

EXACT = {"exact", "native-verified"}
PARTIAL = {"default-retained", "option-only"}
STATES = {
    "exact": "exact", "system": "native-verified", "legacy-partial": "default-retained",
    "hosted-pending": "default-retained", "opt-in-partial": "option-only",
    "held": "held", "missing": "missing",
}
STEPS = (1, 2, *range(4, 13))
PROTECTED = {
    "rdcuehci.sys", "rdcuxhci.sys", "portcls.sys", "ks.sys", "stream.sys",
    "usbd.sys", "wkndis.sys", "win95-ks.sys", "win95-portcls.sys",
}
VERSION = "ntoskrnl.exe", "IoIsWdmVersionAvailable"
CONTROLLERS = {
    "rdcuxhci.sys": "f3c856b676dad5c5157e843b2d894409d72005e17fbb164f17bdcd6f811da785",
    "rdcuehci.sys": "8aa15144f789af523e60393b17b991e74d70c71a64111c0d2a2eb1bd9b0b3565",
}
IMAGE_COLUMNS = (
    "profile", "image", "original default", "step 12 default", "checkpoint default",
    "projected retained-partial withdrawal", "projected default loss", "imports level query",
    "projected withdrawn imports",
)


# The capability behind each blocker comes from its step's contract
# group. Membership uses the existing step manifests.
CONTRACTS = (
    (step1.LOCKS, "XP queued-lock interoperability and handoff"),
    ((step1.FLUSH,), "DPC completion barrier across queues and processors"),
    ((step1.VERSION,), "verified build, service-pack and version structure fields"),
    (step2.PCI, "XP PCI transfer behavior and native comparison"),
    (step2.CACHE, "cache policy, placement, coherent aliases and matched free"),
    (step2.FLOOR, "native registry handle or MDL mapping semantics"),
    (step4.PAIRS, "bus translation, configuration or resource ownership"),
    (step5.PAIRS, "native memory mapping, section residency or pin lifetime"),
    (step6.PAIRS, "dispatcher and locking protocol, processor detection or SMP behavior"),
    (step7.PAIRS, "native process and thread identity or verified system-version facts"),
    (step8.PAIRS, "XP case mapping, arithmetic or the linked callable divide form"),
    (step9.PAIRS, "native callback phase, handle lifetime, timer delivery or UUID allocation"),
    (step10.PAIRS, "XP security, hard-error or verify ownership"),
    (step11.PAIRS, "bounded disk I/O, file ownership, unwind or debugger behavior"),
    (step12.PAIRS, "native DMA, controller, range-list or crash behavior"),
)
CONTRACT_OF = {pair: contract for pairs, contract in CONTRACTS for pair in pairs}
CONTRACT_OF.update({(step12.KERNEL, name): "crash-reason dispatch with the documented dump payload"
                    for name in step12.REASONS})
CONTRACT_OF.update({(step12.KERNEL, name): "shared/conflicting ranges, iteration and allocation rollback"
                    for name in step12.RANGES})
CONTRACT_OF[step2.REG_DELETE_VALUE] = "private handle ownership on other native registry delete failures"
CONTRACT_OF[step12.HAL, "HalAllocateCrashDumpRegisters"] = "native reserved dump resources"
CONTRACT_OF[step12.HAL, "HalMakeBeep"] = "verified native beep behavior"


def replay(audit, original, nt_exports):
    first = {pair: tuple(row[p] for p in PROFILES)
             for pair, row in step1.capabilities().items()}
    return {
        1: first,
        2: step2.capabilities(audit),
        4: step4.capabilities(audit),
        5: step5.capabilities(audit),
        6: step6.capabilities(audit),
        7: step7.capabilities(original),
        8: step8.capability(original, nt_exports),
        9: step9.capability(original, nt_exports),
        10: step10.capability(original, nt_exports),
        11: dict(step11.capabilities(original, nt_exports)),
        12: dict(step12.capabilities(original, nt_exports)),
    }


def matrix(demanded, read=rows, nt_exports=None):
    audit, original, preflight = providers()
    assert demanded == audit.keys() and len(demanded) == 148
    expected = replay(audit, original, nt_exports)
    floor = floor_providers()
    landed = dict(floor)
    resolved = dict(floor)
    origin = dict.fromkeys(floor, "wdm120-state.csv / resolver inventories")
    seen = set()
    for step in STEPS:
        receipt = f"xp-step{step}-capabilities.csv"
        checked = set()
        receipt_states = expected[step]
        if step == 10:
            receipt_states = receipt_states | {step10.VMM_CPU_ALIAS: step10.vmm_cpu_alias(receipt_states)}
        resolved.update(expected[step])
        for row in read(receipt):
            assert list(row) == ["module", "name", *PROFILES], receipt
            pair = row["module"], row["name"]
            states = tuple(row[p] for p in PROFILES)
            assert states == receipt_states.get(pair), (receipt, pair, states)
            assert pair not in checked, (receipt, pair, "duplicate")
            checked.add(pair)
            if step == 10 and pair == step10.VMM_CPU_ALIAS:
                continue
            assert pair in demanded or pair in floor, (receipt, pair)
            assert pair not in seen, (receipt, pair, "duplicate")
            seen.add(pair)
            assert all(state in STATES for state in states), (receipt, pair, states)
            landed[pair] = states
            origin[pair] = receipt
        assert checked == receipt_states.keys(), (receipt, receipt_states.keys() - checked)
    assert not demanded & floor.keys() and demanded <= seen, demanded - seen

    # Step 3 projected a policy change. Its candidate columns do not
    # describe the landed resolvers.
    _, projection = step3.capabilities(audit, original, preflight)
    verify(DATA / "xp-step3-capabilities.csv", projection, False)
    return landed, resolved, origin


def blocker(state, pair):
    name = pair[1]
    if state == "system" and name in CELLS:
        return "Needs runtime verification of native data address and width"
    if state in {"held", "missing"} and name in CELLS:
        return "Needs a verified typed storage provider"
    limits = {
        "hosted-pending": "Default hosted provider needs evidence",
        "legacy-partial": "Retained default needs an exact implementation",
        "opt-in-partial": "Option-only provider needs exact default semantics",
        "held": "No qualified binding",
        "missing": "No provider recorded",
    }
    if state not in limits:
        return ""
    capability = CONTRACT_OF.get(pair, "the WDM contract in wdm120-state.csv and its cited record")
    return f"{limits[state]} for {capability}"


def binding_report(demanded, landed, origin):
    for i, profile in enumerate(PROFILES):
        for pair, states in sorted(landed.items()):
            state = states[i]
            yield (profile, "XP" if pair in demanded else "466", *pair, STATES[state],
                   default(state), option(state), origin[pair], state, blocker(state, pair))


def readiness(default_rows, opted_rows, *, detected, published):
    """Evaluate independent modeled inventories with per-row qualification."""
    exact = detected and published and all(
        len(surface) == size and all(present and verified and state in EXACT
                                     for state, present, verified in surface.values())
        for surface, size in zip(default_rows, (466, 148), strict=True))
    opted = detected and published and all(
        len(surface) == size and all(present and verified and state in EXACT | PARTIAL
                                     for state, present, verified in surface.values())
        for surface, size in zip(opted_rows, (466, 148), strict=True))
    return exact, opted


def comparison(imports, demanded, original, landed, resolved):
    for i, profile in enumerate(PROFILES):
        for pair, states in resolved.items():
            if pair == ADVANCE and profile in GATED:
                assert states[i] == "opt-in-partial"
            elif default(original[pair][i]) or default(landed[pair][i]):
                assert default(states[i]), (profile, pair, "lost default binding")
        for image, pairs in sorted(imports.items()):
            old = all(default(original[pair][i]) for pair in pairs)
            previous = all(default(landed[pair][i]) for pair in pairs)
            current = all(default(resolved[pair][i]) for pair in pairs)
            assert not (old or previous) or current, (profile, image, "lost default image")
            removed = sorted(pair for pair in pairs if resolved[pair][i] == "legacy-partial")
            projected = current and not removed
            if pairs & demanded or image.lower().split("/")[-1] in PROTECTED or VERSION in pairs:
                yield (profile, image, int(old), int(previous), int(current), int(projected),
                       int(previous and not projected), int(VERSION in pairs),
                       "|".join("!".join(pair) for pair in removed))


def class_imports(landed):
    imports = {}
    for name in sorted(PROTECTED - CONTROLLERS.keys()):
        path = ROOT / "scripts/imports" / (name + ".allow")
        pairs = set()
        for line in path.read_text(encoding="ascii").splitlines():
            if line and not line.startswith("#") and "!" in line:
                module, symbol = line.split("!", 1)
                pairs.add((module.lower(), symbol))
        imports["WINWDM/" + name] = pairs & landed.keys()
    return imports


def controller_imports(directory, landed):
    imports = {}
    for name, digest in CONTROLLERS.items():
        path = directory / name
        assert hashlib.sha256(path.read_bytes()).hexdigest() == digest, path
        module_imports = check_nt_imports.imports(path, kit_image=False)
        pairs = {(module, symbol) for module, names in module_imports.items() for symbol in names}
        imports["RDC USB/" + name] = pairs & landed.keys()
    return imports


def inventory(surface=SURFACE, *, write=False, imports=None, controllers=None, nt_exports=None):
    errors, count = check(surface)
    assert not errors and count == 148, (errors, count)
    _, _, rows_of_demand = results(surface)
    demanded = {(LIB_MODULE[row["library"]], row["name"]) for row in rows_of_demand}
    landed, resolved, origin = matrix(demanded, nt_exports=nt_exports)
    gate = gate_capabilities(landed)
    for row in rows(GATE_RECEIPT):
        pair = row["module"], row["name"]
        assert gate[pair] == tuple(row[p] for p in PROFILES), (GATE_RECEIPT, pair)
    bindings = list(binding_report(demanded, landed | gate, origin | dict.fromkeys(gate, GATE_RECEIPT)))
    resolved.update(gate)
    verify(DATA / "xp-step13-bindings.csv", output(
        ("profile", "surface", "module", "name", "classification", "default bound", "opted bound",
         "source", "receipt state", "readiness blocker"), bindings), write)
    audit, original, _ = providers()
    image_imports = {**audited_imports(audit), **class_imports(landed)}
    verify(DATA / "xp-step13-comparison.csv", output(
        IMAGE_COLUMNS, comparison(image_imports, demanded, original, landed, resolved)), write)
    if imports:
        image_imports.update(full_imports(imports, audit, landed))
        verify(DATA / "xp-step13-full.csv", output(
            IMAGE_COLUMNS, comparison(image_imports, demanded, original, landed, resolved)), write)
    if controllers:
        verify(DATA / "xp-step13-controllers.csv", output(
            IMAGE_COLUMNS, comparison(controller_imports(controllers, landed), demanded,
                                      original, landed, resolved)), write)
    return bindings


def completion(surface=SURFACE, *, details=True):
    bindings = inventory(surface)
    complete = True
    for profile in PROFILES:
        counts = Counter()
        incomplete = {"466": {}, "XP": {}}
        default_rows = {"466": {}, "XP": {}}
        opted_rows = {"466": {}, "XP": {}}
        for current, group, module, name, status, bound, opted, _, state, reason in bindings:
            if current != profile:
                continue
            pair = module, name
            verified = state != "hosted-pending" and not (state == "system" and name in CELLS)
            default_rows[group][pair] = status, bound, verified
            opted_rows[group][pair] = status, opted, verified
            if status not in EXACT or not verified:
                counts[group, status] += 1
                incomplete[group][pair] = reason
        exact, opted = readiness(tuple(default_rows.values()), tuple(opted_rows.values()),
                                 detected=True, published=True)
        xp = incomplete["XP"]
        print(f"{profile}: exact default={int(exact)}, opted-in={int(opted)}, "
              f"XP exact readiness={int(not xp)}, "
              f"XP held/missing={counts['XP', 'held'] + counts['XP', 'missing']}, "
              f"XP partial={sum(counts['XP', s] for s in PARTIAL)}")
        if details:
            for (module, name), reason in sorted(xp.items()):
                print(f"  {module}!{name}: {reason}")
        complete &= exact and opted and not xp
    return complete


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    parser.add_argument("--controllers", type=Path)
    parser.add_argument("--nt-exports", type=Path)
    args = parser.parse_args()
    bindings = inventory(write=args.write, imports=args.imports, controllers=args.controllers,
                         nt_exports=args.nt_exports)
    print(f"wdxp_step13_manifest: {len(bindings)} bindings across {len(PROFILES)} profiles")


if __name__ == "__main__":
    main()
