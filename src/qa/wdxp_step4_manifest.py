"""Check the step 4 provider inventory and scoped XP import deltas.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from collections import defaultdict
import csv
import io
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_manifest import DATA, DEFAULT, LIB_MODULE, PROFILES, ROOT
from wdxp_step2_manifest import (
    audit_columns, capabilities as step2_capabilities, check_allowlist, normalize,
    rows, verify,
)
from xp_surface import USABLE, mkw120stub, mkw120sys, native_cover, source_tables, wdm
import wkw120list

HAL = "hal.dll"
KERNEL = "ntoskrnl.exe"
SET_DATA = (HAL, "HalSetBusData")
CONFIG = (KERNEL, "IoGetConfigurationInformation")
REPORTS = {(KERNEL, "IoReportResourceUsage"), (KERNEL, "IoReportResourceForDetection")}
PAIRS = (
    (HAL, "HalAssignSlotResources"),
    (HAL, "HalGetBusDataByOffset"),
    (HAL, "HalGetInterruptVector"),
    SET_DATA,
    (HAL, "HalTranslateBusAddress"),
    (KERNEL, "IoAssignResources"),
    CONFIG,
    (KERNEL, "IoQueryDeviceDescription"),
    (KERNEL, "IoReportDetectedDevice"),
    (KERNEL, "IoReportResourceForDetection"),
    (KERNEL, "IoReportResourceUsage"),
)
SRC = ROOT / "src"


def check_supplement(detectors):
    entries = [row for row in detectors if row["name"] == SET_DATA[1]]
    assert len(entries) == 1, "missing or duplicate HalSetBusData detector"
    entry, = entries
    assert (entry["module"], entry["library"], entry["init"], entry["flags"]) == (
        HAL, "WKW120.SYS", "WkW120Initialize", wkw120list.W120_XP_EXTRA
    ), "HalSetBusData must bind through the default HAL group"


def check_report_lookup(loader):
    assert "resourceExports[] = { WkResExports, NULL }" in loader
    assert '''        a = WkVxdXpDpcLookup(halModule, optedIn, name, same);
        if (a) return a;
        a = WkLoaderLookupTables(resourceExports, FALSE, name);
        if (a) return a;
        a = WkVxdXpMemoryLookup(halModule, optedIn, name);''' in loader, (
        "resource reports must bind unconditionally in the common VMM lookup"
    )


def capabilities(audit):
    native = native_cover(PAIRS, first_edition_later=False)
    check_supplement(wkw120list.names())
    forms = source_tables([SRC / "kernel/wkw120.c"], ("WK_RTL_EXPORT",))
    assert SET_DATA[1] in forms["WkW120Forms"]
    assert (HAL, "HalSetBusDataByOffset") in mkw120sys.read_common(mkw120sys.COMMON)
    allowlist = ROOT / "scripts/imports/wkw120.sys.allow"
    assert "hal.dll!HalSetBusDataByOffset" in allowlist.read_text(encoding="ascii").splitlines()
    build = (SRC / "installer/build_msvc.py").read_text(encoding="ascii")
    assert "'__imp__HalSetBusDataByOffset@24'" in build
    catalog = mkw120stub.CATALOGS
    for edition in ("w98fe", "w98se", "me", *mkw120stub.RELEASES_2000):
        exports = (catalog / edition / "hal.exp").read_text(encoding="ascii").splitlines()
        assert "HalSetBusDataByOffset" in exports, edition
        assert (SET_DATA[1] in exports) == (edition in mkw120stub.RELEASES_2000), edition

    loader = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    default_tables = loader.split("stage2Exports[] = {", 1)[1].split("};", 1)[0]
    assert "WkResExports" not in default_tables
    check_report_lookup(loader)
    for opted in (False, True):
        offered = wdm.vmm_names(opted=opted)
        for pair in PAIRS:
            binds = pair in REPORTS or audit[pair]["WINWDM.386"] != "missing"
            assert (pair[1] in offered) == binds, pair
    host = source_tables([SRC / "host/hexport.c", SRC / "host/hkernel.c"], wdm.HOST_KINDS)
    assert {"HalGetBusDataByOffset", "HalSetBusData"} <= host["halBusData"]
    assert "IoReportResourceUsage" in host["WhKernelOverride"]

    result = {}
    for pair in PAIRS:
        baseline = tuple(normalize(state) for state in audit_columns(audit, pair))
        vmm = "exact" if pair in REPORTS else baseline[0]
        if pair == CONFIG:
            vmm = "hosted-pending"
        nt = baseline[2:6]
        if pair in (SET_DATA, (HAL, "HalGetBusDataByOffset"), (KERNEL, "IoReportResourceUsage")):
            nt = ("hosted-pending",) * 4
        systems = tuple(normalize(native[profile][pair]) for profile in PROFILES[6:])
        assert systems[3:] == ("system",) * 4, pair
        assert pair[1] not in mkw120stub.OVERRIDE_NAMES
        result[pair] = (vmm,) * 2 + nt + systems
    return result


def original(audit, pair):
    return tuple(normalize(state) for state in audit_columns(audit, pair))


def default(state):
    return int(state in DEFAULT)


def option(state):
    return int(default(state) or state == "opt-in-partial")


def previous_providers(audit, step1, step2):
    return {**{pair: original(audit, pair) for pair in audit}, **step1, **step2}


def comparison(audit, after, previous):
    stream = io.StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(("surface", "profile", "image", "module", "name", "original provider",
                  "previous provider", "current provider", "original default", "previous default",
                  "current default", "current option"))
    total = 0
    for pair in PAIRS:
        images = audit[pair]["drivers"].split("|")
        assert len(images) == int(audit[pair]["demand count"]) and all(images)
        total += len(images)
        before = original(audit, pair)
        for index, profile in enumerate(PROFILES):
            prior, current = previous[pair][index], after[pair][index]
            assert default(current) or not default(prior), (profile, pair)
            for image in images:
                out.writerow(("XP extra", profile, image, *pair, before[index], prior, current,
                              default(before[index]), default(prior), default(current), option(current)))
    assert total == 130
    # Carry the protected image and 466-name controls through from step 2.
    for row in rows("xp-step2-comparison.csv"):
        if row["image"] == "(capability)" or row["image"].startswith(("rdcu", "XP/")):
            out.writerow(tuple(row[key] for key in (
                "surface", "profile", "image", "module", "name", "original provider",
                "step 2 provider", "step 2 provider", "original default", "step 2 default",
                "step 2 default", "step 2 option",
            )))
    return stream.getvalue()


def image_comparison(audit, after, prior_providers):
    """Recompute image deltas across all 148 demanded XP-extra pairs."""
    images = defaultdict(list)
    for pair, row in audit.items():
        if row["class"] == USABLE and row["drivers"]:
            for image in row["drivers"].split("|"):
                images[image].append(pair)
    assert len({pair for imports in images.values() for pair in imports}) == 148
    stream = io.StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(("profile", "image", "original default", "previous default", "current default",
                  "current option", "step 4 pairs changed"))
    for index, profile in enumerate(PROFILES):
        lost = set()
        original_lost = set()
        for image, imports in sorted(images.items()):
            scope = sorted(set(imports) & set(PAIRS))
            if not scope:
                continue
            baseline = {pair: original(audit, pair)[index] for pair in imports}
            previous = {pair: prior_providers[pair][index] for pair in imports}
            current = {pair: after[pair][index] if pair in after else state
                       for pair, state in previous.items()}
            original_binds = all(map(default, baseline.values()))
            old_binds = all(map(default, previous.values()))
            new_binds = all(map(default, current.values()))
            if old_binds and not new_binds:
                lost.add(image)
            if original_binds and not new_binds:
                original_lost.add(image)
            changes = "|".join(pair[1] for pair in scope if previous[pair] != current[pair])
            out.writerow((profile, image, int(original_binds), int(old_binds),
                          int(new_binds), int(all(map(option, current.values()))), changes))
        assert not lost and not original_lost, (profile, lost, original_lost)
    return stream.getvalue()


def selftest(write=False):
    audit = {(LIB_MODULE[row["library"]], row["name"]): row for row in rows("xp-surface.csv")}
    assert set(PAIRS).isdisjoint((row["Module"].lower(), row["Name"]) for row in rows("wdm120-state.csv"))
    after = capabilities(audit)
    step1 = {(row["module"], row["name"]): tuple(row[profile] for profile in PROFILES)
             for row in rows("xp-step1-capabilities.csv")}
    previous = previous_providers(audit, step1, step2_capabilities(audit))
    check_allowlist("wwxpbus", (SET_DATA, (HAL, "HalGetBusData"), (HAL, "HalSetBusDataByOffset"),
                                (KERNEL, "DbgPrint")))
    check_allowlist("wwxpres", ((KERNEL, "IoReportResourceUsage"),))
    check_allowlist("wwxpdet", ((KERNEL, "IoReportResourceForDetection"),))
    stream = io.StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(("module", "name", *PROFILES))
    for pair, states in after.items():
        out.writerow((*pair, *states))
    verify(DATA / "xp-step4-capabilities.csv", stream.getvalue(), write)
    verify(DATA / "xp-step4-comparison.csv", comparison(audit, after, previous), write)
    verify(DATA / "xp-step4-images.csv", image_comparison(audit, after, previous), write)
    print("wdxp_step4_manifest: 11 XP pairs, 130 imports, 13 profiles, exact 95 resource reports, zero default-binding losses")


if __name__ == "__main__":
    if sys.argv[1:] not in ([], ["selftest"], ["--write"]):
        raise SystemExit("usage: wdxp_step4_manifest.py [selftest | --write]")
    selftest(sys.argv[1:] == ["--write"])
