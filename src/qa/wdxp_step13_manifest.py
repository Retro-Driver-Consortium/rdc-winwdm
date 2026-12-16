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
from wdxp_step4_manifest import default, normalize, option
from wdxp_step8_manifest import audited_imports, full_imports
from wdxp_step10_manifest import CELLS
from xp_surface import SURFACE, check, check_nt_imports, mkw120sys, native_cover, results
import wkw120list

EXACT = {"exact", "native-verified"}
PARTIAL = {"default-retained", "option-only", "conditional"}
STATES = {
    "exact": "exact", "system": "native-verified", "legacy-partial": "default-retained",
    "hosted-pending": "default-retained", "opt-in-partial": "option-only",
    "held": "held", "missing": "missing", "fingerprint-partial": "conditional",
}
STEPS = (1, 2, *range(4, 13))
# Record 0090's portable names by the PROFILES columns now bound by default:
# 95 (0, 1), NT 3.1 to 4.0 (2 to 5), 98 FE, SE and Me (6 to 8).
PORTABLE_0090 = {
    ("ntoskrnl.exe", "ExIsProcessorFeaturePresent"): (0, 1, 2, 3, 4, 6, 7, 8),
    ("ntoskrnl.exe", "ExUuidCreate"): (0, 1, 2, 3, 4, 5, 6, 7, 8),
    ("ntoskrnl.exe", "DbgPrintEx"): (0, 1, 2, 3, 4, 5),
    ("ntoskrnl.exe", "vDbgPrintEx"): (0, 1, 2, 3, 4, 5),
    ("ntoskrnl.exe", "RtlValidSecurityDescriptor"): (0, 1),
    ("ntoskrnl.exe", "RtlValidRelativeSecurityDescriptor"): (0, 1, 2, 3, 4, 5),
    # The A rows (record 0090, sections 3.2, 3.9 and 3.19): the 98-family
    # fast-mutex try and divide forms, Windows 95's divide behind its
    # exception segment (record 0094), and Windows 95's per-thread
    # hard-error mode and device to verify.
    ("hal.dll", "ExTryToAcquireFastMutex"): (6, 7, 8),
    ("ntoskrnl.exe", "RtlLargeIntegerDivide"): (0, 1, 6, 7, 8),
    ("ntoskrnl.exe", "IoSetThreadHardErrorMode"): (0, 1),
    ("ntoskrnl.exe", "IoGetDeviceToVerify"): (0, 1),
    ("ntoskrnl.exe", "IoSetHardErrorOrVerifyDevice"): (0, 1),
    # The scheduling names (record 0090, sections 3.3 and 3.4): the flush
    # barrier bound without the option on 95 and by the host on NT 3.1 to
    # 4.0 (not on a multiprocessor NT 3.1 or 3.50), the held-lock pulse on
    # NT 3.1 and 3.50, and Windows 95's base-priority setter.
    ("ntoskrnl.exe", "KeFlushQueuedDpcs"): (0, 1, 2, 3, 4, 5),
    ("ntoskrnl.exe", "KePulseEvent"): (2, 3),
    ("ntoskrnl.exe", "KeSetBasePriorityThread"): (0, 1),
}
PROTECTED = {
    "rdcuehci.sys", "rdcuxhci.sys", "portcls.sys", "ks.sys", "stream.sys",
    "usbd.sys", "win95-ks.sys", "win95-portcls.sys",
}
VERSION = "ntoskrnl.exe", "IoIsWdmVersionAvailable"
CONTROLLERS = {
    "rdcuxhci.sys": "f3c856b676dad5c5157e843b2d894409d72005e17fbb164f17bdcd6f811da785",
    "rdcuehci.sys": "8aa15144f789af523e60393b17b991e74d70c71a64111c0d2a2eb1bd9b0b3565",
}
IMAGE_COLUMNS = (
    "profile", "image", "original default", "preceding default", "checkpoint default",
    "projected retained-partial withdrawal", "projected default loss", "imports level query",
    "projected withdrawn imports", "binding condition",
)
IMPORT_RECEIPT = "xp-step3-gate-imports.csv"
KERNEL = step12.KERNEL
CRITICAL = {(KERNEL, name) for name in wkw120list.FE_PLATFORM}
EVENTS = {(KERNEL, "IoCreate" + kind + "Event") for kind in ("Notification", "Synchronization")}
DELAY = KERNEL, "KeDelayExecutionThread"
SYNCH = "hal.dll", "KeAcquireSpinLockRaiseToSynch"
PRIVILEGE = KERNEL, "SeSinglePrivilegeCheck"
TARGET_CHANGE = KERNEL, "IoReportTargetDeviceChangeAsynchronous"
SHARED_WAIT = KERNEL, "ExAcquireSharedWaitForExclusive"
EJECT = KERNEL, "IoRequestDeviceEject"
MERGE = KERNEL, step12.MERGE
FAMILY95 = PROFILES[:2]
FAMILY98 = PROFILES[6:9]
MUTEX_STATE = KERNEL, "KeReadStateMutex"
REGISTRY_95 = ("The ANSI-only VMM registry cannot preserve arbitrary counted Unicode names "
               "or UTF-16 value bytes. Representable names, and the string data of values in "
               "the native registry, use IFSMgr UniToBCS/BCSToUni in the system ANSI code page; "
               "string data beyond ASCII converts only at PASSIVE_LEVEL and takes the service's "
               "own default character when lossy. Lossy names are refused. Volatile overlay "
               "values keep their bytes as given.")
REGISTRY_READ_95 = (REGISTRY_95 + " The VMM also lacks the Align64 value information classes "
                    "and an atomic value snapshot.")
BLOCKERS_95 = {
    step2.REG_WRITE: REGISTRY_95,
    step2.REG_DELETE_VALUE: REGISTRY_95,
    (KERNEL, "ZwQueryValueKey"): REGISTRY_READ_95,
    (KERNEL, "ZwEnumerateValueKey"): REGISTRY_READ_95,
    (KERNEL, "ObReferenceObjectByHandle"): (
        "This backend has no validated lookup of the caller's Win32 handles and refuses "
        "UserMode before lookup. KernelMode gets the typed lookup of its own handle table, "
        "without pseudo-handle handling."
    ),
}
FE_CONDITION = "FE NTKERN fingerprint matched"
ORIGIN98 = "src/installer/wkw120list.py / 98-family resolver"
# KeDelayExecutionThread (all three systems) and KeAcquireSpinLockRaiseToSynch
# (98 SE and Me, kept out by the detection) are scoped (record 0109 section 3): a driver loaded by
# NTKERN's own loader keeps the system's form; the exact form is the
# adopted-image condition. On 98 FE the spin lock form is published to every
# driver (section 3.2).
SCOPED_CONDITION = "Exact form for adopted images and direct WKW120.SYS imports only"
FE_SYNCH_CONDITION = "Published to every driver on 98 FE (no native HAL export)"
TARGET_CHANGE_CONDITION = "Requires the 1.20 or 6.00 option on the 98 family"


def binding_condition(profile, pairs):
    return FE_CONDITION if profile == "98 FE" and pairs & CRITICAL else ""


def live_binding_condition(profile, pairs):
    region = binding_condition(profile, pairs)
    target = TARGET_CHANGE_CONDITION if profile in FAMILY98 and TARGET_CHANGE in pairs else ""
    return " / ".join(filter(None, (region, target)))


def supplement_98():
    detectors = {(row["module"], row["name"]): row for row in wkw120list.names()}
    for pair in CRITICAL:
        assert detectors[pair]["flags"] == wkw120list.W120_PLATFORM, pair
        assert detectors[pair]["requires"] in {name for _, name in CRITICAL} - {pair[1]}, pair
    assert detectors[DELAY]["flags"] == wkw120list.W120_XP_EXTRA | wkw120list.W120_SCOPED, DELAY
    assert detectors[SYNCH]["flags"] == wkw120list.W120_XP_EXTRA, SYNCH
    assert detectors[PRIVILEGE]["flags"] == wkw120list.W120_XP_EXTRA
    # Option-only, and published only once the VxD has bound the image
    # hold (WkW120CanSupply98; record 0109, section 6.1).
    assert detectors[TARGET_CHANGE]["flags"] == (wkw120list.W120_OPTION | wkw120list.W120_PLATFORM | wkw120list.W120_REFUSED)
    for pair in (SHARED_WAIT, EJECT):
        assert detectors[pair]["flags"] & wkw120list.W120_REFUSED
    for pair in EVENTS:
        assert detectors[pair]["flags"] == 0, pair
    return CRITICAL | EVENTS | {DELAY, SYNCH, PRIVILEGE, TARGET_CHANGE, SHARED_WAIT, EJECT}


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


def matrix(demanded, read=rows, nt_exports=None, historical=False):
    audit, original, preflight = providers()
    assert demanded == audit.keys() and len(demanded) == 148
    expected = replay(audit, original, nt_exports)
    floor = floor_providers(historical=historical)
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
    live = step12.landed_ranges()
    origin.update(dict.fromkeys(live, "src/kernel/wdmrange.c / resolver inventories"))
    for pair in supplement_98() & landed.keys():
        before = landed[pair]
        if pair in CRITICAL:
            states = ("fingerprint-partial", "legacy-partial", "legacy-partial")
        elif pair == DELAY:
            states = ("legacy-partial",) * 3
        elif pair == TARGET_CHANGE:
            states = ("opt-in-partial",) * 3
        elif pair in (SHARED_WAIT, EJECT):
            states = before[6:9]
        else:
            assert pair in EVENTS and before[6:9] == ("legacy-partial",) * 3, pair
            continue
        live[pair] = (*before[:6], *states, *before[9:])
        origin["98", pair] = ORIGIN98
    # Record 0090: the portable names whose forms now do what XP's do are
    # bound by default on these profiles, each pending its guest reading;
    # the step receipts above stay as they were read.
    for pair, columns in PORTABLE_0090.items():
        before = live.get(pair, landed[pair])
        live[pair] = tuple("hosted-pending" if i in columns else state for i, state in enumerate(before))
    # Keep the replayed receipts intact and qualify the live Windows 95 providers.
    for pair in BLOCKERS_95:
        before = landed[pair]
        assert before[:2] == ("exact",) * 2, pair
        live[pair] = ("legacy-partial",) * 2 + before[2:]
    landed.update(live)
    resolved.update(live)
    snprintf = step11.KERNEL, mkw120sys.SNPRINTF
    current = native_cover([snprintf])
    for matrix_states in (landed, resolved):
        before = matrix_states[snprintf]
        matrix_states[snprintf] = (*before[:6], *(normalize(current[p][snprintf]) for p in PROFILES[6:]))
    origin[snprintf] += " / design record 0042"
    return landed, resolved, origin


def blocker(state, pair, profile):
    name = pair[1]
    if profile in FAMILY95 and state == "legacy-partial" and pair in BLOCKERS_95:
        return BLOCKERS_95[pair]
    if profile in FAMILY98 and pair in CRITICAL:
        return ("Class B. NTKERN raises/restores virtual IRQL and lacks separate normal "
                "and special kernel APC deferral.")
    if profile in FAMILY98 and pair in EVENTS:
        return (r"Refuses \BaseNamedObjects and non-kernel calls. NTKERN lacks a Win32 "
                "shared event namespace and XP kernel-handle scope.")
    if profile in FAMILY98 and pair == DELAY:
        return ("Native load: NTKERN's delay answers STATUS_TIMEOUT for an elapsed delay "
                "(class C: one export address for every image, no per-image binding).")
    if profile in FAMILY98 and pair == SYNCH:
        if profile == "98 FE":
            return ""
        return ("Native load: the HAL export raises to 28 "
                "(class C: one export address for every image, no per-image binding).")
    if profile in FAMILY98 and pair == PRIVILEGE:
        return ("KernelMode TRUE matches XP. UserMode FALSE (class C): NTKERN and "
                "VWIN32 cannot authenticate an effective process or impersonation token.")
    if profile in FAMILY98 and pair == TARGET_CHANGE:
        return "Class C. NTKERN's synchronous target change report returns STATUS_NOT_IMPLEMENTED."
    if profile in FAMILY98 and pair == SHARED_WAIT:
        return "Class C. Native shared grants lack retryable owner insertion after wake."
    if pair == EJECT and profile == "98 FE":
        return "Class C. CONFIGMG has no native eject transaction."
    if pair == EJECT and profile in FAMILY98:
        return "Native async devnode eject. XP PDO validation and the worker PDO reference differ."
    if pair == MERGE and state == "held":
        return "No qualified range-list merge provider."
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


def source_of(origin, profile, pair):
    # The 98-family resolver is the source of the 98 rows only.
    if profile in FAMILY98 and origin[pair] != GATE_RECEIPT:
        return origin.get(("98", pair), origin[pair])
    return origin[pair]
# Later records that change a row of this report after step 12; the
# receipts above stay as they were read. Record 0098 supplies version
# facts on NT 3.1 to 3.51, so the two version names are offered there
# under the option as on NT 4.0, and one implementation answers them on
# all four (record 0086, section 3.7). Record 0107
# keeps KeSetTimerEx exact per name for one-shot use and names its
# periodic class B limit on the same three systems.
LEGACY_NT3 = ("NT 3.1", "NT 3.50", "NT 3.51")
LATER = {
    **{(profile, ("ntoskrnl.exe", name)): ("opt-in-partial", "record 0098 / record 0086 section 3.7",
                                           "Option-only provider; record 0098 version facts")
       for profile in (*LEGACY_NT3, "NT 4.0") for name in ("RtlGetVersion", "RtlVerifyVersionInfo")},
    **{(profile, ("ntoskrnl.exe", "KeSetTimerEx")): (None, None,
                                                     "One-shot use exact; periodic timer class B (record 0107)")
       for profile in LEGACY_NT3},
    # Record 0096: the NT 3.1 Lite acquires that can wait lack the owner
    # priority boost and the wait timeout and diagnostics, so they are
    # retained by default as class B. The release grants in the native
    # order but wakes an exclusive waiter without the priority boost and
    # does not stop on a release by a thread that holds nothing.
    **{("NT 3.1", ("ntoskrnl.exe", name)): ("legacy-partial", "record 0096 / wdm120-state.csv",
                                               "Class B: no resource-owner priority boost and no resource wait "
                                               "timeout or deadlock report while waiting (record 0096)")
       for name in ("ExAcquireResourceExclusiveLite", "ExAcquireResourceSharedLite",
                    "ExAcquireSharedStarveExclusive", "ExAcquireSharedWaitForExclusive")},
    **{("NT 3.1", ("ntoskrnl.exe", name)): ("legacy-partial", "record 0096 / wdm120-state.csv",
                                               "Class B: native grant order (queued readers first after a final "
                                               "exclusive release, first writer after a final shared release); "
                                               "an exclusive grant wakes the waiter without the priority boost, "
                                               "and a release by a thread that holds nothing returns instead of "
                                               "stopping with RESOURCE_NOT_OWNED (record 0096)")
       for name in ("ExReleaseResourceLite", "ExReleaseResourceForThreadLite")},
    # Record 0098: the host's IoCreateNotificationEvent on NT 3.1 to 3.51
    # returns a handle valid only in the calling process; XP returns a
    # kernel handle, and these systems have no kernel handle table.
    **{(profile, ("ntoskrnl.exe", "IoCreateNotificationEvent")): (
        "legacy-partial", "record 0098 / winwdm-12-audit.csv",
        "Class B: the handle is valid only in the calling process; XP returns a kernel handle "
        "(record 0098)")
       for profile in LEGACY_NT3},
}


def binding_report(demanded, landed, origin):
    for i, profile in enumerate(PROFILES):
        for pair, states in sorted(landed.items()):
            state = states[i]
            source, note = source_of(origin, profile, pair), blocker(state, pair, profile)
            state_override, source_override, note = LATER.get((profile, pair), (None, None, note))
            state = state_override or state
            source = source_override or source
            condition = (SCOPED_CONDITION if profile in FAMILY98 and pair == DELAY else
                         live_binding_condition(profile, {pair}))
            yield (profile, "XP" if pair in demanded else "466", *pair, STATES[state],
                   default(state), option(state), source, state, note, condition)
        if profile in FAMILY98:
            synch = "exact" if profile == "98 FE" else "legacy-partial"
            for pair, state in ((SYNCH, synch), (PRIVILEGE, "legacy-partial")):
                condition = ((FE_SYNCH_CONDITION if profile == "98 FE" else SCOPED_CONDITION)
                             if pair == SYNCH else "")
                yield (profile, "supplemental", *pair, STATES[state], default(state), option(state),
                       ORIGIN98, state, blocker(state, pair, profile), condition)
        state = "system" if profile.startswith("2000 ") else "held"
        yield (profile, "supplemental", *MERGE, STATES[state], default(state), option(state),
               "resolver inventories / xp-surface.csv", state, blocker(state, MERGE, profile), "")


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


def provider_states(bindings):
    states = {}
    for profile, _, module, name, _, bound, opted, _, receipt, *_ in bindings:
        state = receipt
        if not bound and opted:
            state = "opt-in-partial"
        assert bool(bound) == bool(default(state)) and bool(opted) == bool(option(state))
        states.setdefault((module, name), [None] * len(PROFILES))[PROFILES.index(profile)] = state
    return states


def comparison(imports, demanded, original, landed, resolved):
    for i, profile in enumerate(PROFILES):
        withdrawn = {(step10.KERNEL, "ObGetObjectSecurity"), (step10.KERNEL, "ObReleaseObjectSecurity")} \
            if profile in {"NT 3.1", "NT 3.50"} else set()
        if profile in FAMILY98:
            withdrawn.add(MUTEX_STATE)  # record 0109
        for pair, states in resolved.items():
            if pair not in original or pair not in landed:
                continue
            if (pair == ADVANCE and profile in GATED or
                    pair == TARGET_CHANGE and profile in FAMILY98):
                assert states[i] == "opt-in-partial"
            elif binding_condition(profile, {pair}):
                assert states[i] == "fingerprint-partial"
            elif pair not in withdrawn and (default(original[pair][i]) or default(landed[pair][i])):
                assert default(states[i]), (profile, pair, "lost default binding")
        for image, pairs in sorted(imports.items()):
            old = all(default(original[pair][i]) for pair in pairs)
            condition = live_binding_condition(profile, pairs)
            previous = all(default(landed[pair][i]) or landed[pair][i] == "fingerprint-partial"
                           for pair in pairs)
            unbound = {pair for pair in pairs if not default(resolved[pair][i])
                       and resolved[pair][i] != "fingerprint-partial"}
            current = not unbound
            # The earlier 98-family inventory counted the worker as
            # default. The image hold is installed by either option.
            allowed = withdrawn | ({TARGET_CHANGE} if profile in FAMILY98 else set())
            assert not (old or previous) or unbound <= allowed, (profile, image, "lost default image")
            removed = sorted(pair for pair in pairs if resolved[pair][i] == "legacy-partial"
                             and not (profile in FAMILY98 and pair in CRITICAL))
            projected = current and not removed
            if pairs & demanded or image.lower().split("/")[-1] in PROTECTED or VERSION in pairs:
                yield (profile, image, int(old), int(previous), int(current), int(projected),
                       int(previous and not projected), int(VERSION in pairs),
                       "|".join("!".join(pair) for pair in removed), condition)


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


def recorded_imports():
    imports = {}
    for row in rows(IMPORT_RECEIPT):
        image = row["image"]
        assert image not in imports, image
        imports[image] = {tuple(binding.split("!", 1))
                          for binding in row["tracked imports"].split("|") if binding}
    return imports
MEMORY_RECORD = "wdm-120-xp-memory.md"


RESOURCE_OPTIONS = {
    (step4.HAL, "HalAssignSlotResources"): {
        **dict.fromkeys(("95 retail", "95 OSR2"), "Owned CONFIGMG assignment reuse needs guest reading"),
        "NT 3.1": "Native ResourceMap claim for an existing hosted PCI decode needs guest reading",
    },
    (step4.KERNEL, "IoAssignResources"): {
        "NT 3.1": "ISA candidate selection and native ResourceMap claim lifetime need guest reading",
    },
    (step4.KERNEL, "IoQueryDeviceDescription"): dict.fromkeys(
        ("95 retail", "95 OSR2", "98 FE", "98 SE", "Me"),
        "CONFIGMG bus snapshot and mechanism-1 bus-zero witness need guest reading; no controller or peripheral description tree"),
    (step4.KERNEL, "IoReportResourceForDetection"): dict.fromkeys(
        ("NT 3.1", "NT 3.50", "NT 3.51", "NT 4.0"),
        "Independent native ResourceMap claims, conflicting native owners and zero-count release need guest reading"),
    (step4.HAL, "HalGetBusDataByOffset"): dict.fromkeys(
        ("98 FE", "98 SE", "Me"),
        "Mechanism-1 PCI reads including early boot and the last configuration byte need guest reading; without mechanism 1 the native prefix remains"),
}


def resource_and_memory_options(row):
    profile, surface, module, name = row[:4]
    if surface != "XP":
        return row
    reason = RESOURCE_OPTIONS.get((module, name), {}).get(profile)
    if reason and row[8] == "held":
        return (*row[:4], "option-only", 0, 1, row[7], "opt-in-partial", reason)
    if module != step5.KERNEL:
        return row
    if profile in ("NT 3.51", "NT 4.0") and name in ("MmMapViewInSessionSpace", "MmUnmapViewInSessionSpace"):
        return (*row[:4], "default-retained", 1, 1, row[7], "legacy-partial",
                "needs guest reading: native system view ABI, section references and single-session scope")
    if profile in ("98 FE", "98 SE", "Me"):
        if name in ("MmAllocateNonCachedMemory", "MmFreeNonCachedMemory", "MmIsNonPagedSystemAddressValid"):
            return (*row[:4], "option-only", 0, 1, row[7], "opt-in-partial",
                    "needs guest reading: fixed UC mapping, effective cache attributes and allocation lifetime")
        if (module, name) in step2.CACHE:
            return (*row[:9], "Native plain free cannot retire a supplement contiguous allocation")
    return row


def owned_memory_bindings(row):
    profile, surface, module, name = row[:4]
    if profile not in ("95 retail", "95 OSR2") or module != step5.KERNEL:
        return row
    if surface == "XP" and name in step5.SYSTEM_VIEW | step5.SESSION_VIEW:
        return (*row[:4], "default-retained", 1, 1, row[7], "hosted-pending",
                "Owned anonymous resident section views need guest reading and pageable backing")
    if surface == "XP" and name == step5.SECTION:
        return (*row[:9], "Hosted image section handles and final unpin need guest reading")
    if surface == "466" and name in {"MmMapLockedPagesSpecifyCache", "MmProtectMdlSystemAddress"}:
        reason = ("Owned kernel aliases only; user addresses and priority policy remain partial"
                  if name == "MmMapLockedPagesSpecifyCache" else
                  "Owned supervisor aliases support write-bit protection; guest validation pending")
        return (*row[:4], "default-retained", 1, 1, row[7], "legacy-partial", reason)
    return row


def memory_bindings(row):
    profile, surface, module, name = row[:4]
    if surface != "XP" or module != step5.KERNEL:
        return row
    if profile in ("98 SE", "Me"):
        if name == step5.VALID:
            return (*row[:4], "default-retained", 1, 1, MEMORY_RECORD, "hosted-pending",
                    "Requires a qualified VMM recursive directory view; guest validation pending")
        if name in step5.VIDEO:
            return (*row[:4], "exact", 1, 1, MEMORY_RECORD, "exact", "")
    if profile in ("95 retail", "95 OSR2", "NT 3.1", "NT 3.50", "NT 3.51"):
        if name == "MmUnmapVideoDisplay":
            return (*row[:4], "exact", 1, 1, MEMORY_RECORD, "exact", "")
        if name == "MmMapVideoDisplay":
            blocker = ("No selectable uncached or write-combined physical mappings"
                       if profile.startswith("95 ") else "Native I/O mapper has no write-combined cache type")
            return (*row[:4], "default-retained", 1, 1, MEMORY_RECORD, "legacy-partial", blocker)
    return row


SECURITY_VERSION_RECORD = "wdm-120-xp-security-version.md"


def security_version_bindings(row):
    profile, _, module, name = row[:4]
    if module != step7.KERNEL:
        return row
    later_9x = profile in ("98 SE", "Me")
    windows_95 = profile in ("95 retail", "95 OSR2")
    if name == "KdDebuggerEnabled" and (later_9x or windows_95):
        return (*row[:4], "default-retained", 1, 1, SECURITY_VERSION_RECORD, "legacy-partial",
                "VMM supplies a debugger installation snapshot with no independent enable state or notification")
    address_and_version = {"PsGetVersion", "MmSystemRangeStart", "MmUserProbeAddress"}
    if ((later_9x or windows_95) and name in address_and_version or
            later_9x and name == "MmHighestUserAddress" or
            profile == "NT 3.1" and name == "MmIsThisAnNtAsSystem"):
        return (*row[:4], "exact", 1, 1, SECURITY_VERSION_RECORD, "exact", "")
    if name in {"ObGetObjectSecurity", "ObReleaseObjectSecurity"}:
        if later_9x:
            return (*row[:4], "exact", 1, 1, SECURITY_VERSION_RECORD, "exact", "")
        if profile == "NT 3.51":
            return (*row[:4], "default-retained", 1, 1, SECURITY_VERSION_RECORD, "legacy-partial",
                    "Handle query cannot acquire or release a borrowed object-manager security descriptor")
        if profile in ("NT 3.1", "NT 3.50"):
            return (*row[:4], "held", 0, 0, SECURITY_VERSION_RECORD, "held",
                    "No ZwQuerySecurityObject or object-manager descriptor export")
    return row


FRAME_RECORD = "wdm-120-xp-debug-frames.md"
NT_FRAME_PROFILES = {"NT 3.1", "NT 3.50", "NT 3.51", "NT 4.0"}
WIN95_FRAME_PROFILES = {"95 retail", "95 OSR2"}


def debug_frame_bindings(row):
    profile, surface, module, name = row[:4]
    if surface != "XP" or module != step11.KERNEL:
        return row
    if name == "DbgBreakPointWithStatus" and profile in NT_FRAME_PROFILES - {"NT 4.0"}:
        return (*row[:4], "exact", 1, 1, FRAME_RECORD, "exact", "")
    if name in step11.RAISE:
        if profile in {"NT 3.1", "NT 3.50"}:
            return (*row[:4], "exact", 1, 1, FRAME_RECORD, "exact", "")
        if profile in WIN95_FRAME_PROFILES:
            return (*row[:4], "option-only", 0, 1, FRAME_RECORD, "opt-in-partial",
                    "WINWDM SEH segment required; no native ring-0 SEH chain for foreign frames")
    if name == "RtlGetCallersAddress" and profile in WIN95_FRAME_PROFILES | {"98 SE", "Me"}:
        return (*row[:4], "default-retained", 1, 1, FRAME_RECORD, "legacy-partial",
                "No native VMM or NTKERN stack bounds for cross-page frames outside WINWDM stacks")
    if name == "RtlWalkFrameChain" and profile in NT_FRAME_PROFILES:
        return (*row[:4], "default-retained", 1, 1, FRAME_RECORD, "legacy-partial",
                "No qualified user trap-frame or user stack bounds for flag 1")
    return row


def dma_bindings(row):
    profile, surface, module, name = row[:4]
    if profile not in WIN95_FRAME_PROFILES or surface != "XP" or module != step12.HAL:
        return row
    if name == "HalAllocateCrashDumpRegisters":
        return (*row[:4], "option-only", 0, 1, row[7], "hosted-pending",
                "Needs guest reading of the resident reserve and crash token on both 95 editions and XP HALs")
    if name in step12.DMA:
        return (*row[:9],
                "Needs guest reading of XP selector and cache behavior and owned VDMAD transfers on both 95 editions")
    return row


def group6_bindings(row):
    profile, surface, module, name = row[:4]
    if module != step11.KERNEL:
        return row
    if profile in {"NT 3.1", "NT 3.50"} and name in {"ObGetObjectSecurity", "ObReleaseObjectSecurity"}:
        return (*row[:4], "option-only", 0, 1, SECURITY_VERSION_RECORD, "opt-in-partial",
                "needs guest reading: NtQuerySecurityObject in KernelMode in the System process supplies a copy only")
    if surface == "XP" and name == "RtlWalkFrameChain":
        if profile in WIN95_FRAME_PROFILES:
            return (*row[:4], "option-only", 0, 1, FRAME_RECORD, "opt-in-partial",
                    "needs guest reading: owned kernel bounds and the active Win32 gateway's captured client stack")
        if profile in NT_FRAME_PROFILES:
            return (*row[:9],
                    "needs guest reading: bounded kernel walk; flag 1 has no qualified trap and TEB provider")
    return row


B3_9X = WIN95_FRAME_PROFILES | {"98 FE", "98 SE", "Me"}
B3_TIMER_NAMES = {"ZwCreateTimer", "ZwSetTimer", "ZwCancelTimer"}


def b3_bindings(row):
    profile, surface, module, name = row[:4]
    if module != step11.KERNEL:
        return row
    if surface == "466" and profile in {"NT 3.1", "NT 3.50"} and name in {
        "ObGetObjectSecurity", "ObReleaseObjectSecurity",
    }:
        return (*row[:9], "Needs guest reading of the owned descriptor loan and object-reference rundown")
    if surface != "XP":
        return row
    if name == "RtlWalkFrameChain" and profile in NT_FRAME_PROFILES:
        return (*row[:9], "Needs guest reading of kernel bounds and the image-qualified user trap and TIB")
    if name == "RtlWalkFrameChain" and profile in B3_9X:
        return (*row[:4], "option-only", 0, 1, FRAME_RECORD, "opt-in-partial",
                "Needs guest reading of WINWDM-owned kernel bounds and Win32 gateway client frames")
    if name == "SeAccessCheck" and profile in B3_9X:
        return (*row[:4], "option-only", 0, 1, SECURITY_VERSION_RECORD, "opt-in-partial",
                "Needs guest reading of the owned LocalSystem and Everyone subject policy")
    if name in B3_TIMER_NAMES and profile in B3_9X:
        return (*row[:4], "option-only", 0, 1, row[7], "opt-in-partial",
                "Needs guest reading of hosted handle consumers and issuing-thread timer APC rundown")
    if name == "RtlGetCallersAddress" and profile in B3_9X:
        return (*row[:4], "default-retained", 1, 1, FRAME_RECORD, "legacy-partial",
                "Needs guest reading of hosted cross-page walks. Foreign NTKERN stacks lack verified bounds")
    return row


B6_TIMER_RECORD = "wdm-120-hosted-timers.md"
B6_TIMER_ROUTING = {"ZwClose", "ObReferenceObjectByHandle", "ObReferenceObjectByPointer",
                    "ObfReferenceObject", "ObfDereferenceObject"}
B6_TIMER_NOTE = "Needs guest reading of the private NT timer family; native object namespaces remain separate"


def b6_bindings(row):
    profile, surface, module, name = row[:4]
    if profile not in NT_FRAME_PROFILES or module != step11.KERNEL:
        return row
    if surface == "XP" and name in B3_TIMER_NAMES:
        if row[4] == "held":
            return (*row[:4], "option-only", 0, 1, B6_TIMER_RECORD, "opt-in-partial", B6_TIMER_NOTE)
        return (*row[:7], B6_TIMER_RECORD, row[8], B6_TIMER_NOTE)
    if surface == "466" and name in B6_TIMER_ROUTING:
        return (*row[:7], B6_TIMER_RECORD, row[8],
                "Opted-in hosted calls route owned timers; ordinary handles and pointers retain their providers")
    return row


def reserved_mapping_bindings(row):
    profile, surface, module, name = row[:4]
    if (profile in FAMILY98 and surface == "466" and module == KERNEL and
            name in wkw120list.RESERVED_MAPPING_98):
        return (*row[:4], "option-only", 0, 1, "src/kernel/wkw120opt.c", "opt-in-partial",
                "Write-back alias requires verified frames and cache policy; invalid calls are refused without an XP bug check")
    return row


def mutex_state_bindings(row):
    profile, surface, module, name = row[:4]
    if profile in FAMILY98 and surface == "XP" and (module, name) == MUTEX_STATE:
        return (*row[:4], "held", 0, 0, "0109-wdm-120-98-family-exact-bindings.md", "held",
                "NTKERN backs KMUTEX with a VWIN32 mutex and keeps no dispatcher signal state or owner; "
                "native acquisitions, releases and thread teardown bypass the supplement")
    return row


def mdl_2000_bindings(row):
    profile, surface, module, name = row[:4]
    if not profile.startswith("2000 ") or surface != "466" or module != step5.KERNEL:
        return row
    record = "0041-wdm-120-supplement-names.md"
    if name in step2.mkw120stub.MDL_MAP_OVERRIDES:
        return (*row[:4], "default-retained", 1, 1, record, "legacy-partial",
                "Native uniform cache template and no PFN cache attributes; kernel alias needs guest reading")
    if name == "MmProtectMdlSystemAddress":
        return (*row[:7], record, "opt-in-partial",
                "No XP protected-PTE fault and unmap support for PAGE_NOACCESS; guest reading pending")
    return row


def verify_comparison(path, entries, write):
    expected = output(IMAGE_COLUMNS, entries)
    if write:
        verify(path, expected, write)
        return
    # Keep the historical rows, but compare only the class images in scope.
    current = []
    for line in path.read_text(encoding="ascii").splitlines(keepends=True):
        image = line.split(",", 2)[1]
        if image.startswith("WINWDM/") and image.removeprefix("WINWDM/") not in PROTECTED:
            continue
        current.append(line)
    current = "".join(current)
    assert current == expected, path.name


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
    binding_columns = ("profile", "surface", "module", "name", "classification", "default bound",
                       "opted bound", "source", "receipt state", "readiness blocker")
    hosted_reinit = {"95 retail", "95 OSR2", "NT 3.1", "NT 3.50", "NT 3.51", "NT 4.0"}
    current = [
        (*row[:4], "default-retained", 1, 1, "wdm-120-hosted-reinitialization.md", "legacy-partial",
         "CONFIGMG starts stacks independently with no global hosted boot completion signal"
         if row[0].startswith("95 ") else "Native I/O manager has no exported boot-device completion phase")
        if row[0] in hosted_reinit and row[2:4] == (step12.KERNEL, step9.BOOT)
        else (*row[:4], "exact", 1, 1, "wdm-120-hosted-reinitialization.md", "exact", "")
        if row[0] in hosted_reinit and row[2:4] == (step12.KERNEL, step9.NORMAL)
        else (*row[:4], "exact", 1, 1, "wdm-120-legacy-controller-beep.md", "exact", "")
        if row[0] in ("95 retail", "95 OSR2", "98 SE", "Me")
        and (row[2:4] == (step12.HAL, "HalMakeBeep") or
             row[2] == step12.KERNEL and row[3] in step12.CONTROLLERS)
        else row for row in bindings
    ]
    resolved.update(gate)
    binding_path = DATA / "xp-step13-bindings.csv"
    # The initial inline edits and legacy transforms return ten fields.
    # Inherit the condition from the input unless the transform supplies one.
    def keep_condition(row, updated):
        return (*updated, row[10]) if len(updated) == 10 else updated

    current = [keep_condition(base, row) for base, row in zip(bindings, current, strict=True)]
    for transform in (memory_bindings, security_version_bindings, debug_frame_bindings,
                      dma_bindings, group6_bindings, resource_and_memory_options,
                      owned_memory_bindings, b3_bindings, b6_bindings,
                      reserved_mapping_bindings, mutex_state_bindings, mdl_2000_bindings):
        current = [keep_condition(row, transform(row)) for row in current]
    verify(binding_path, output((*binding_columns, "binding condition"), current), write)
    checkpoint = provider_states(current)
    audit, original, _ = providers()
    image_imports = {**audited_imports(audit), **class_imports(landed)}
    verify_comparison(DATA / "xp-step13-comparison.csv",
                      comparison(image_imports, demanded, original, landed, checkpoint), write)
    receipt = recorded_imports()
    audit_images = {image: pairs for image, pairs in receipt.items()
                    if pairs and image.startswith(("DRIVER/", "SP3/", "loose/"))}
    controller_images = {image: receipt[image] for image in
                         ("RDC USB/" + name for name in CONTROLLERS)}
    if imports:
        assert audit_images == full_imports(imports, audit, landed)
    if controllers:
        assert controller_images == controller_imports(controllers, landed)
    verify_comparison(DATA / "xp-step13-full.csv",
                      comparison(image_imports | audit_images, demanded, original, landed, checkpoint), write)
    verify(DATA / "xp-step13-controllers.csv", output(
        IMAGE_COLUMNS, comparison(controller_images, demanded, original, landed, checkpoint)), write)
    return current


def completion(surface=SURFACE, *, details=True):
    bindings = inventory(surface)
    complete = True
    for profile in PROFILES:
        counts = Counter()
        incomplete = {"466": {}, "XP": {}}
        default_rows = {"466": {}, "XP": {}}
        opted_rows = {"466": {}, "XP": {}}
        for current, group, module, name, status, bound, opted, _, state, reason, _ in bindings:
            if current != profile or group == "supplemental":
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
