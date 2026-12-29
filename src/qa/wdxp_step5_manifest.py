"""Check the step 5 memory providers and the XP SP3 import deltas.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from collections import defaultdict
import csv
import io
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_manifest import DATA, LIB_MODULE, PROFILES, ROOT
from wdxp_step2_manifest import CACHE, check_allowlist, rows, verify
from wdxp_step4_manifest import REPORTS, check_report_lookup, default, option, original
from xp_surface import USABLE, mkw120stub, native_cover, source_tables, wdm
import wkw120list

KERNEL = "ntoskrnl.exe"
CONTIGUOUS = {"MmAllocateContiguousMemory", "MmFreeContiguousMemory", "MmGetPhysicalAddress"}
VALID = "MmIsAddressValid"
OWNED = "MmIsNonPagedSystemAddressValid"
SECTION = "MmLockPagableSectionByHandle"
UNCACHED = {"MmAllocateNonCachedMemory", "MmFreeNonCachedMemory"}
VIDEO = {"MmMapVideoDisplay", "MmUnmapVideoDisplay"}
SYSTEM_VIEW = {"MmMapViewInSystemSpace", "MmUnmapViewInSystemSpace"}
SECURE = {"MmSecureVirtualMemory", "MmUnsecureVirtualMemory"}
SESSION_VIEW = {"MmMapViewInSessionSpace", "MmUnmapViewInSessionSpace"}
NAMES = CONTIGUOUS | {VALID, OWNED, SECTION, "MmMapUserAddressesToPage"} | (
    UNCACHED | VIDEO | SYSTEM_VIEW | SECURE | SESSION_VIEW
)
PAIRS = tuple((KERNEL, name) for name in sorted(NAMES))
SRC = ROOT / "src"


def capabilities(audit):
    native = native_cover(PAIRS, first_edition_later=False)
    # The earlier receipt stays at its checkpoint. The later supplement
    # publishes these names only on SE and Me.
    supplement = VIDEO | {VALID}
    detectors = [row for row in wkw120list.names() if row["name"] in supplement]
    assert {row["name"] for row in detectors} == supplement
    assert all(row["flags"] == (wkw120list.W120_XP_EXTRA | wkw120list.W120_SE_LATER) for row in detectors)
    native_early = CONTIGUOUS | UNCACHED | {VALID, OWNED}
    native_nt351 = native_early | {SECTION} | SYSTEM_VIEW | SECURE
    nt_names = (native_early, native_early, native_nt351, native_nt351 | VIDEO)
    vmm_exact = CONTIGUOUS | {VALID}
    host = wdm.host_names(opted=True)
    assert host & NAMES == {SECTION}, "legacy NT should delegate every native memory name"
    svc = source_tables([SRC / "kernel/wdmsvc.c"], wdm.HOST_KINDS)
    assert SECTION in svc["WkSvcExports"]
    resolver = (SRC / "host/hexport.c").read_text(encoding="ascii")
    fallback = resolver.index("lookup((const WH_EXPORT *)WkSvcExports, name)")
    assert resolver.index('real("ntoskrnl.exe", name, usbdTable)') < fallback
    assert resolver.index('real("hal.dll", name, usbdTable)') < fallback

    owned_views = SYSTEM_VIEW | SESSION_VIEW
    assert wdm.vmm_names() & NAMES == vmm_exact | {SECTION} | owned_views
    assert wdm.vmm_names(opted=True) & NAMES == vmm_exact | {SECTION, OWNED} | owned_views
    loader = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    assert "WkVxdXpMemoryLookup(halModule, optedIn, name)" in loader
    lookup = (SRC / "kernel/vxd_lookup.c").read_text(encoding="ascii")
    assert "WkMemoryApproximateExports, NULL" in lookup
    assert "WkMemoryApproximateExports" not in loader.split("stage2Exports[] = {", 1)[1].split("};", 1)[0]
    check_report_lookup(loader)
    assert all({name for _, name in REPORTS} <= wdm.vmm_names(opted=opted)
               for opted in (False, True))

    stub = (SRC / "w120/wkw120stubsys.c").read_text(encoding="ascii")
    assert NAMES.isdisjoint(mkw120stub.OVERRIDE_NAMES)
    assert all(f'"{name}"' not in stub for name in NAMES)
    result = {}
    for pair in PAIRS:
        name = pair[1]
        baseline = original(audit, pair)
        vmm = "exact" if name in vmm_exact else "held"
        if name == SECTION:
            vmm = "hosted-pending"
        elif name == OWNED:
            vmm = "opt-in-partial"
        nt = tuple("system" if name in exports else "hosted-pending" if name == SECTION
                   else "held" for exports in nt_names)
        assert baseline[2:6] == tuple("exact" if x == "hosted-pending" else x for x in nt)
        systems = tuple(native[profile][pair] for profile in PROFILES[6:])
        later = (("missing", "exact", "exact") if name in supplement else
                 ("system" if name in CONTIGUOUS else "missing",) * 3)
        assert systems == later + ("system",) * 4
        assert baseline[6:] == (("system" if name in CONTIGUOUS else "held",) * 3
                                + ("system",) * 4)
        result[pair] = (vmm,) * 2 + nt + baseline[6:]
    return result


def comparison(audit, after):
    stream = io.StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(("surface", "profile", "image", "module", "name", "original provider",
                  "previous provider", "current provider", "original default", "previous default",
                  "current default", "current option"))
    total = 0
    for pair, states in after.items():
        images = audit[pair]["drivers"].split("|")
        assert len(images) == int(audit[pair]["demand count"]) and all(images)
        total += len(images)
        for profile, prior, current in zip(PROFILES, original(audit, pair), states):
            assert default(prior) == default(current), (profile, pair)
            for image in images:
                out.writerow(("XP extra", profile, image, *pair, prior, prior, current,
                              default(prior), default(prior), default(current), option(current)))
    assert total == 107
    # Reuse the protected rows already carried forward by step 4.
    for row in rows("xp-step4-comparison.csv"):
        if row["surface"] != "XP extra" or row["image"].startswith(("rdcu", "XP/")):
            out.writerow(row.values())
    return stream.getvalue()


def image_comparison(audit, after):
    """Use all 148 XP-extra pairs and carry through the actual prior steps."""
    baseline = {pair: original(audit, pair) for pair in audit}
    previous = baseline.copy()
    for step in (1, 2, 4):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            previous[row["module"], row["name"]] = tuple(row[p] for p in PROFILES)
    current = previous | after
    images = defaultdict(list)
    demanded = {pair: row for pair, row in audit.items() if row["class"] == USABLE and row["drivers"]}
    assert len(demanded) == 148
    for pair, row in demanded.items():
        for image in row["drivers"].split("|"):
            images[image].append(pair)
    stream = io.StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(("profile", "image", "original default", "previous default", "current default",
                  "previous option", "current option", "step 5 pairs changed"))
    for index, profile in enumerate(PROFILES):
        cumulative_losses = set()
        for image, imports in sorted(images.items()):
            old_bind, prior_bind, new_bind = (
                all(default(states[pair][index]) for pair in imports)
                for states in (baseline, previous, current)
            )
            assert prior_bind == new_bind, (profile, image)
            if old_bind and not new_bind:
                cumulative_losses.add(image)
            scope = sorted(set(imports) & after.keys())
            if scope:
                changes = "|".join(name for m, name in scope
                                   if previous[m, name][index] != current[m, name][index])
                old_option, new_option = (
                    all(option(states[pair][index]) for pair in imports) for states in (previous, current)
                )
                assert new_option or not old_option, (profile, image)
                out.writerow((profile, image, int(old_bind), int(prior_bind), int(new_bind),
                              int(old_option), int(new_option), changes))
        assert not cumulative_losses, (profile, cumulative_losses)
    return stream.getvalue()


def check_probes():
    common = CONTIGUOUS | {"DbgPrint"}
    build = (SRC / "installer/build_msvc.py").read_text(encoding="ascii")
    for image, flag, names in (
        ("wwxpval", "VALID", common | {VALID}),
        ("wwxpown", "OWNED", common | {VALID, OWNED}),
    ):
        assert re.search(r"\bo\['" + image.upper() + r"'\].*'qa/wwxpmem\.c', '-DWK_PROBE_" + flag + "'", build)
        entries = (ROOT / f"scripts/imports/{image}.sys.allow").read_text(encoding="ascii").splitlines()
        assert sorted(line for line in entries if line and not line.startswith("#")) == [
            f"{KERNEL}!{name}" for name in sorted(names)
        ]
    for image, names in (
        ("wwxpmem", common),
        ("wwxpnc", UNCACHED | {"DbgPrint"}),
        ("wwxpsect", {SECTION, "DbgPrint", "MmLockPagableDataSection", "MmUnlockPagableImageSection"}),
    ):
        check_allowlist(image, tuple((KERNEL, name) for name in names))


def selftest(write=False):
    audit = {(LIB_MODULE[row["library"]], row["name"]): row for row in rows("xp-surface.csv")}
    assert len(PAIRS) == 17 and set(PAIRS).isdisjoint(CACHE)
    assert set(PAIRS).isdisjoint((row["Module"].lower(), row["Name"]) for row in rows("wdm120-state.csv"))
    after = capabilities(audit)
    check_probes()
    stream = io.StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(("module", "name", *PROFILES))
    for pair, states in after.items():
        out.writerow((*pair, *states))
    verify(DATA / "xp-step5-capabilities.csv", stream.getvalue(), write)
    verify(DATA / "xp-step5-comparison.csv", comparison(audit, after), write)
    verify(DATA / "xp-step5-images.csv", image_comparison(audit, after), write)
    print("wdxp_step5_manifest: 17 XP pairs, 107 imports, 13 profiles, zero new or cumulative default-binding losses")


if __name__ == "__main__":
    if sys.argv[1:] not in ([], ["selftest"], ["--write"]):
        raise SystemExit("usage: wdxp_step5_manifest.py [selftest | --write]")
    selftest(sys.argv[1:] == ["--write"])
