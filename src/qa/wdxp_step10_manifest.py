"""Compare the sixteen step 10 bindings against both default baselines.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter
from pathlib import Path

from wdxp_step1_manifest import DATA, PROFILES, ROOT
from wdxp_step2_manifest import check_allowlist, rows, verify
from wdxp_step3_manifest import output, providers
from wdxp_step4_manifest import default, option
from wdxp_step8_manifest import KERNEL, audited_imports, full_imports, source
from xp_surface import host_resolve, mkw120sys, native_cover, source_tables, wdm
import struct
import wkw120list


VALID = "SeValidSecurityDescriptor"
ASSIGN = {"SeAssignSecurity", "SeDeassignSecurity"}
SECURITY = {VALID, "SeAccessCheck"} | ASSIGN
SET_VERIFY = "IoSetHardErrorOrVerifyDevice"
INFO = "IoRaiseInformationalHardError"
MODE = "IoSetThreadHardErrorMode"
GET_VERIFY = "IoGetDeviceToVerify"
VERIFY = {SET_VERIFY, INFO, MODE, GET_VERIFY, "IoRaiseHardError"}
TABLE = "HalDispatchTable"
CPU = "KeNumberProcessors"
VMM_CPU_ALIAS = "hal.dll", CPU
KD = "KdDebuggerEnabled"
HIGH = "MmHighestUserAddress"
PROBE = "MmUserProbeAddress"
RANGE = "MmSystemRangeStart"
CELLS = {TABLE, CPU, HIGH, PROBE, RANGE, KD, "NlsMbOemCodePageTag"}
PAIRS = tuple((KERNEL, name) for name in sorted(SECURITY | VERIFY | CELLS))
PROBES = {
    "wwxpadr": {HIGH, PROBE},
    "wwxpcpu": {CPU},
    "wwxphrd": {INFO, MODE},
    "wwxpsec": {VALID},
    "wwxpvfy": {INFO, SET_VERIFY},
    "wwxpsys": {TABLE, RANGE, "KdDebuggerEnabled", "NlsMbOemCodePageTag"},
    "wwxpvdv": {SET_VERIFY, "IoGetDeviceToVerify", "IoSetDeviceToVerify", "IoAllocateIrp",
                "IoCreateDevice", "IoDeleteDevice", "IoFreeIrp", "KeGetCurrentThread"},
}


def data_exports(path):
    data = path.read_bytes()
    opt, optional, offset, _ = mkw120sys.image_layout(data)
    export_rva, export_size = struct.unpack_from("<II", data, opt + 96)
    directory = offset(export_rva, 40)
    count, count_names, routines, names, ordinals = struct.unpack_from("<5I", data, directory + 20)
    sections = struct.unpack_from("<H", data, opt - 18)[0]
    result = {}
    for i in range(count_names):
        rva, = struct.unpack_from("<I", data, offset(names + 4 * i, 4))
        at = offset(rva)
        name = data[at:data.index(bytes(1), at)].decode("ascii")
        if name not in CELLS:
            continue
        ordinal, = struct.unpack_from("<H", data, offset(ordinals + 2 * i, 2))
        assert ordinal < count
        rva, = struct.unpack_from("<I", data, offset(routines + 4 * ordinal, 4))
        assert not export_rva <= rva < export_rva + export_size
        width = 4 if name in {TABLE, HIGH, PROBE, RANGE} else 1
        assert rva % width == 0
        for j in range(sections):
            at = opt + optional + 40 * j
            size, va, raw_size = struct.unpack_from("<III", data, at + 8)
            if va <= rva and rva + width <= va + (size or raw_size):
                flags, = struct.unpack_from("<I", data, at + 36)
                assert flags & 0x40000000 and not flags & 0x22000000, (path, name, hex(flags))
                break
        else:
            raise AssertionError((path, name, rva))
        result[name] = struct.unpack_from("<I", data, offset(rva, 4))[0] if name == TABLE else None
    return result


def check_paths():
    vmm = wdm.vmm_names()
    host = wdm.host_names()
    # Record 0090, section 3.9: Windows 95 keeps the mode and the device to
    # verify per thread; this step's receipt keeps its states and step 13
    # carries the change.
    verify95 = {SET_VERIFY, INFO, MODE, GET_VERIFY}
    held95 = (SECURITY | VERIFY | CELLS) - (verify95 | {VALID, CPU})
    assert (SECURITY | VERIFY) & vmm == verify95 | {VALID}
    assert "IoSetDeviceToVerify" not in wdm.vmm_names(opted=True)
    assert not (held95 - {RANGE, PROBE, KD}) & wdm.vmm_names(opted=True)
    assert (SECURITY | VERIFY) & host == {VALID}
    assert (SECURITY | VERIFY) & wdm.host_names(opted=True) == {VALID}
    lookup = source("kernel/vxd_loader.c")
    assert "WkXpDataSize(name, same)" in lookup and "(PVOID)&WkVxdNumberProcessors" in lookup
    refuse = lookup.index("return STATUS_PROCEDURE_NOT_FOUND;")
    preflight = lookup.index("WkXpDataSize(name, same)", lookup.index("/* Required built-in bindings"))
    assert preflight < lookup.index("WkReturnSystemPages(*pageHandle);", preflight) < refuse
    assert refuse < lookup.index("WkImageSectionsAdd(image", refuse) < lookup.index("library = WkLibLoadFrom", refuse)
    assert refuse < lookup.index("address = (PVOID)notImplemented;", refuse)
    assert "if (NT_SUCCESS(r->Status) && (!r->Missing || (q->Flags & WK_LOAD_RUN)))" in lookup
    nt = source("host/hexport.c")
    assert nt.index("WhSystemData(name, bytes)") < nt.index('real("ntoskrnl.exe", name, usbdTable)')
    tables = source_tables([ROOT / "src/host/hkernel.c"], wdm.HOST_KINDS)
    assert tables["WhXpDataFallback"] == {HIGH, PROBE, KD}
    entry, = [row for row in wkw120list.names() if row["name"] == VALID]
    assert (entry["module"], entry["library"], entry["flags"]) == (KERNEL, "WKW120.SYS", wkw120list.W120_XP_EXTRA)
    registered = {row["name"] for row in wkw120list.names()}
    assert (SECURITY | VERIFY | CELLS) & registered == {VALID, HIGH, RANGE, PROBE, KD, "NlsMbOemCodePageTag"}
    stub = source("w120/wkw120stub.c")
    assert stub.index("Wk120NativeData(name, sameDataName)") < stub.index("address = MmGetSystemRoutineAddress(&u);")
    build = source("installer/build_msvc.py")
    for name in CELLS:
        assert f"'{name} DATA'" in build
    for suffix in "lua":
        imports = (ROOT / f"scripts/imports/wkw120{suffix}.sys.allow").read_text(encoding="ascii").splitlines()
        assert {f"{KERNEL}!{name}" for name in CELLS} <= set(imports)


def capability(original, nt_exports):
    check_paths()
    native = native_cover(PAIRS, first_edition_later=False)
    if nt_exports:
        for index, system in enumerate(host_resolve.SYSTEMS, 2):
            paths = [nt_exports / system / f for f in ("ntoskrnl.exe", "hal.dll")]
            paths = [path if path.is_file() else path.with_name(path.name.upper()) for path in paths]
            exported = set.union(*(host_resolve.pe_exports(path) for path in paths))
            data = {}
            for path in paths:
                data.update(data_exports(path))
            for pair in PAIRS:
                name = pair[1]
                present = original[pair][index] == "system"
                assert present == (name in (data if name in CELLS else exported)), (system, name)
            if TABLE in data:
                assert data[TABLE] == 1, (system, data[TABLE])

    result = {}
    for pair in PAIRS:
        name = pair[1]
        base = original[pair]
        vmm = ("exact" if name in {VALID, CPU} else
               "legacy-partial" if name in {SET_VERIFY, INFO} else "held")
        nt = list(base[2:6])
        if name == VALID:
            nt[0] = "exact"
        if name == KD:
            nt = [state if state == "system" else "legacy-partial" for state in nt]
        if name == TABLE:
            nt[2:] = ["legacy-partial"] * 2
        later = tuple(native[p][pair] for p in PROFILES[6:])
        assert later[3:] == ("system",) * 4, (pair, later)
        old98 = ("exact" if name in {VALID, HIGH} else "system" if name in ASSIGN else "missing")
        assert later[:3] == (old98,) * 3, (pair, later)
        supplement = "legacy-partial" if name == HIGH else "held" if old98 == "missing" else old98
        adopted = ("legacy-partial",) * 4 if name == TABLE else later[3:]
        result[pair] = (vmm,) * 2 + tuple(nt) + (supplement,) * 3 + adopted
    return result


def vmm_cpu_alias(canonical):
    # This module spelling has no demand in the audited XP pairs.
    after = canonical[KERNEL, CPU][:2]
    assert all(map(default, after)), VMM_CPU_ALIAS
    return after + ("",) * (len(PROFILES) - 2)


def compare(imports, original, previous, current, detail=False):
    pairs_out, images = [], []
    for i, profile in enumerate(PROFILES):
        for pair in current:
            assert all(not default(matrix[pair][i]) or default(current[pair][i])
                       for matrix in (original, previous)), (profile, pair)
        for image, pairs in sorted(imports.items()):
            affected = pairs.intersection(PAIRS)
            matrixes = original, previous, current
            bound = tuple(int(all(default(matrix[pair][i]) for pair in pairs)) for matrix in matrixes)
            assert not (bound[0] or bound[1]) or bound[2], (profile, image)
            if not affected:
                continue
            opted = tuple(int(all(option(matrix[pair][i]) for pair in pairs)) for matrix in (previous, current))
            changed = "|".join(name for module, name in sorted(affected)
                               if previous[module, name][i] != current[module, name][i])
            images.append((profile, image, *bound, *opted, changed))
            if detail:
                for pair in sorted(affected):
                    states = tuple(matrix[pair][i] for matrix in matrixes)
                    pairs_out.append((profile, image, *pair, *states, *map(default, states), option(states[-1])))
    return pairs_out, images


def selftest(write=False, imports=None, nt_exports=None):
    audit, original, previous = providers()
    for step in (1, 2, 4, 5, 6, 7, 8, 9):
        for row in rows(f"xp-step{step}-capabilities.csv"):
            pair = row["module"], row["name"]
            assert pair not in PAIRS, (step, pair)
            if pair in previous:
                previous[pair] = tuple(row[profile] for profile in PROFILES)
    assert len(PAIRS) == 16 and sum(int(audit[pair]["demand count"]) for pair in PAIRS) == 146
    after = capability(original, nt_exports)
    current = previous | after
    for probe, names in PROBES.items():
        check_allowlist(probe, [(KERNEL, name) for name in names | {"DbgPrint"}])

    detail, images = compare(audited_imports(audit), original, previous, current, detail=True)
    assert len(detail) == 146 * len(PROFILES)
    verify(DATA / "xp-step10-capabilities.csv", output(
        ("module", "name", *PROFILES),
        [(*pair, *after[pair]) for pair in PAIRS] + [(*VMM_CPU_ALIAS, *vmm_cpu_alias(after))],
    ), write)
    verify(DATA / "xp-step10-comparison.csv", output((
        "profile", "image", "module", "name", "original provider", "previous provider",
        "current provider", "original default", "previous default", "current default", "current option",
    ), detail), write)
    columns = ("profile", "image", "original default", "previous default", "current default",
               "previous option", "current option", "step 10 pairs changed")
    verify(DATA / "xp-step10-images.csv", output(columns, images), write)
    if imports:
        _, images = compare(full_imports(imports, audit, previous), original, previous, current)
        verify(DATA / "xp-step10-full.csv", output(columns, images), write)
    for i, profile in enumerate(PROFILES):
        tally = Counter(after[pair][i] for pair in PAIRS)
        print(f"{profile}: {tally['exact']} exact, {tally['system']} native, "
              f"{tally['legacy-partial']} retained partial, {tally['opt-in-partial']} opt-in, "
              f"{tally['held']} held, 0 default losses (original / previous)")
    print("wdxp_step10_manifest: 16 pairs, 146 image imports, 13 profiles, 0 default losses")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("selftest",), nargs="?")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--imports", type=Path)
    parser.add_argument("--nt-exports", type=Path)
    args = parser.parse_args()
    selftest(args.write, args.imports, args.nt_exports)
