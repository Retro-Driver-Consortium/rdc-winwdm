"""Check the step 2 capability matrix and scoped before/after imports.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import csv
import io
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_manifest import DATA, DEFAULT, LIB_MODULE, PROFILES, ROOT
from xp_surface import mkw120stub, native_cover, source_tables, wdm

SRC = ROOT / "src"
PCI = (("hal.dll", "HalGetBusData"), ("hal.dll", "HalSetBusDataByOffset"))
CACHE = (("ntoskrnl.exe", "MmAllocateContiguousMemorySpecifyCache"),
         ("ntoskrnl.exe", "MmFreeContiguousMemorySpecifyCache"))
REGISTRY = ("ntoskrnl.exe", "RtlQueryRegistryValues")
REG_DELETE_KEY = ("ntoskrnl.exe", "ZwDeleteKey")
REG_DELETE_VALUE = ("ntoskrnl.exe", "ZwDeleteValueKey")
REG_WRITE = ("ntoskrnl.exe", "ZwSetValueKey")
MDL_CACHE = ("ntoskrnl.exe", "MmMapLockedPagesSpecifyCache")
FLOOR = (REGISTRY, REG_DELETE_KEY, REG_DELETE_VALUE, REG_WRITE, MDL_CACHE)
PAIRS = (*PCI, *CACHE, *FLOOR)
PROTECTED = {
    ("rdcuxhci.sys", PCI[0]), ("rdcuehci.sys", PCI[0]), ("rdcuehci.sys", PCI[1]),
    *((driver, REGISTRY) for driver in ("rdcuxhci.sys", "rdcuehci.sys", "XP/portcls.sys", "XP/USBSTOR.SYS")),
    *((driver, MDL_CACHE) for driver in ("XP/portcls.sys", "XP/USBSTOR.SYS", "XP/stream.sys", "XP/ks.sys")),
}


def rows(name):
    with (DATA / name).open(encoding="ascii", newline="") as f:
        return list(csv.DictReader(f))


def audit_columns(audit, pair):
    values = audit[pair]
    return tuple(values["WINWDM.386" if profile.startswith("95 ") else profile] for profile in PROFILES)


def capabilities(audit):
    native = native_cover(PAIRS, before_mdl_overrides=True, first_edition_later=False)
    vmm = source_tables([SRC / "kernel/vxd_pci.c", SRC / "kernel/vxd_mem.c"], wdm.VMM_KINDS)
    loader = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    default_tables = loader.split("stage2Exports[] = {", 1)[1].split("};", 1)[0]
    assert all(table in default_tables for table in ("WkPciExports", "WkMemoryExports", "WkRegistryExports"))
    assert all(name in vmm["WkPciExports"] for _, name in PCI)
    assert all(name in vmm["WkMemoryExports"] for _, name in CACHE)

    vmm_names = wdm.vmm_names()
    host_names = wdm.host_names()
    host = source_tables([SRC / "host/hexport.c", SRC / "host/hwdm.c", SRC / "host/hreg.c"], wdm.HOST_KINDS)
    assert all(name in host["halBusData"] for _, name in PCI)
    resolver = (SRC / "host/hexport.c").read_text(encoding="ascii")
    assert "lookup(WhKernelFallback5, name)" in resolver
    assert "lookup(WhRegistryOverride, name)" in resolver and REGISTRY[1] in host["WhRegistryOverride"]
    assert all(name in vmm_names and name in host_names for _, name in FLOOR)
    assert all(name in host["WhKernelFallback5"] and name not in host["WhApproximateExports"] for _, name in CACHE)
    assert all(name not in mkw120stub.OVERRIDE_NAMES for _, name in CACHE)
    for profile in mkw120stub.RELEASES_2000:
        kernel = mkw120stub.CATALOGS / profile / "ntoskrnl.exp"
        exports = set(kernel.read_text(encoding="ascii").splitlines())
        assert all(name in exports for _, name in CACHE), profile
    stub_tables = (SRC / "w120/wkw120stubsys.c").read_text(encoding="ascii")
    assert all(('"' + name + '"') not in stub_tables for _, name in CACHE)

    result = {}
    for pair in PAIRS:
        native_states = tuple(native[profile][pair] for profile in PROFILES[6:])
        if pair in PCI:
            assert native_states == ("system",) * 7
            hosted = ("hosted-pending",) * 2 + audit_columns(audit, pair)[2:6]
        elif pair in CACHE:
            assert native_states == ("missing",) * 3 + ("system",) * 4
            hosted = ("legacy-partial",) * 6
        else:
            hosted = ("exact",) * 6
            expected = {
                REGISTRY: "system", REG_DELETE_KEY: "system", REG_DELETE_VALUE: "partial",
                REG_WRITE: "system", MDL_CACHE: "partial",
            }
            assert native_states == (expected[pair],) * 3 + ("system",) * 4
        result[pair] = hosted + tuple(normalize(state) for state in native_states)
    return result


def normalize(provider):
    return {"missing": "held", "partial": "legacy-partial"}.get(provider, provider)


def scoped_imports(audit):
    counts = 0
    for pair in (*PCI, *CACHE):
        drivers = audit[pair]["drivers"].split("|")
        assert len(drivers) == int(audit[pair]["demand count"]) and all(drivers)
        counts += len(drivers)
        for driver in drivers:
            yield "XP extra", driver, pair, range(len(PROFILES))
    assert counts == 66
    for driver, pair in sorted(PROTECTED):
        if pair in PCI:
            profiles = range(2)
        elif pair == REGISTRY:
            profiles = range(2, 6)
        else:
            profiles = range(6, 9)
        surface = "XP extra" if pair in PCI else "466"
        yield surface, driver, pair, profiles

    floor = {(row["Module"].lower(), row["Name"]): row for row in rows("wdm120-state.csv")}
    assert all(pair in floor for pair in FLOOR) and len(floor) == 466
    for pair in FLOOR:
        yield "466", "(capability)", pair, range(len(PROFILES))


def comparisons(audit, after):
    stream = io.StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(("surface", "profile", "image", "module", "name", "original provider",
                  "previous provider", "step 2 provider", "original default", "previous default",
                  "step 2 default", "step 2 option"))
    for surface, driver, pair, profiles in scoped_imports(audit):
        current = after[pair]
        if surface == "XP extra":
            original = tuple(normalize(state) for state in audit_columns(audit, pair))
            # Record 0065 had already supplied the PCI mechanism 1 provider.
            previous = ("hosted-pending",) * 2 + original[2:] if pair in PCI else original
        elif pair == REGISTRY:
            original = ("exact",) * 2 + ("legacy-partial",) * 4 + ("system",) * 7
            previous = ("exact",) * 6 + ("system",) * 7  # Record 0066.
        else:
            # The other floor rows are controls outside this step's changes.
            original = previous = current
        for index in profiles:
            before_default = original[index] in DEFAULT
            previous_default = previous[index] in DEFAULT
            default = current[index] in DEFAULT
            assert not ((before_default or previous_default) and not default), (driver, pair, PROFILES[index])
            out.writerow((surface, PROFILES[index], driver, *pair, original[index], previous[index],
                          current[index], int(before_default), int(previous_default), int(default),
                          int(default or current[index] == "opt-in-partial")))
    return stream.getvalue()


def check_allowlist(image, expected, source=None):
    allowlist = ROOT / "scripts/imports" / (image + ".sys.allow")
    entries = [line for line in allowlist.read_text(encoding="ascii").splitlines()
               if line and not line.startswith("#")]
    assert set(entries) == {"!".join(pair) for pair in expected} and len(entries) == len(expected)
    build = (SRC / "installer/build_msvc.py").read_text(encoding="ascii")
    assert re.search(r"\bo\['" + image.upper() + r"'\].*'qa/" + (source or image) + r"\.c'", build)


def verify(path, expected, write):
    if write:
        path.write_bytes(expected.replace("\n", "\r\n").encode("ascii"))
    assert path.read_text(encoding="ascii") == expected, path.name


def selftest(write=False):
    audit = {(LIB_MODULE[row["library"]], row["name"]): row for row in rows("xp-surface.csv")}
    manifest = capabilities(audit)
    debug = ("ntoskrnl.exe", "DbgPrint")
    check_allowlist("wwxppci", (*PCI, debug))
    check_allowlist("wwxpcach", (*CACHE, debug, ("ntoskrnl.exe", "MmGetPhysicalAddress")))
    stream = io.StringIO()
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(("module", "name", *PROFILES))
    for pair, states in manifest.items():
        out.writerow((*pair, *states))
    verify(DATA / "xp-step2-capabilities.csv", stream.getvalue(), write)
    verify(DATA / "xp-step2-comparison.csv", comparisons(audit, manifest), write)
    print("wdxp_step2_manifest: 4 XP pairs, 5 floor checks, 13 profiles, no scoped default binding loss")


if __name__ == "__main__":
    if sys.argv[1:] not in ([], ["selftest"], ["--write"]):
        raise SystemExit("usage: wdxp_step2_manifest.py [selftest | --write]")
    selftest(sys.argv[1:] == ["--write"])
