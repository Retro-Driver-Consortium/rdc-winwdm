"""Audit the XP kernel and HAL imports outside wdm.lib (roadmap task 1.7).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
from pathlib import Path
import re
import runpy
import struct
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent / "installer")]
import check_nt_imports
import host_resolve
import mkw120stub
import mkw120sys
import native_surface
import wdm_level_surface as wdm

SURFACE = wdm.SURFACE_CSV.with_name("xp-surface.csv")
BACKENDS = ("WINWDM.386", "NT 3.1", "NT 3.50", "NT 3.51", "NT 4.0",
            "98 FE", "98 SE", "Me", "2000 RTM", "2000 SP1", "2000 SP3", "2000 SP4")
LIBRARIES = {"ntoskrnl.exe": "ntoskrnl.lib", "hal.dll": "hal.lib"}
MODULES = (*LIBRARIES, "ndis.sys")
USABLE = "wdm-usable"
OTHER = "not-wdm-usable"
STATUS = ("exact", "partial", "missing", "system")
COLUMNS = ("name", "library", "class", "header ref", "demand count", *BACKENDS, "drivers")
XP_ROWS = 1110
COMMENTS = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
MACRO = re.compile(r"^\s*#\s*define\s+(\w+)(.*)$")
# Common calling-convention aliases and actual import declarations in the XP headers.
FUNCTION = re.compile(r"^(?:(?:\w+|\*)[ \t]+)*([A-Za-z_]\w*)[ \t]*\(")
DATA = re.compile(r"^\s*(?:extern|NTSYSAPI|NTHALAPI|NTKERNELAPI)\b[^;=]*?\b(\w+)\s*(?:\[[^]]*\])?\s*;")
FASTCALL = re.compile(r"@(\w+)@\d+")
EXCLUDED = re.compile(
    r"^(?:FsRtl|Cc|Ntfs|Se[A-Z]|Ps(?:Get(?:CurrentProcessSessionId|Process\w+|Thread\w+)"
    r"|Set(?:CreateProcessNotifyRoutine|CreateThreadNotifyRoutine|LoadImageNotifyRoutine)"
    r"|Remove(?:CreateThreadNotifyRoutine|LoadImageNotifyRoutine)|Lookup\w+)"
    r"|(?:Nt|Zw)(?:OpenProcess|QueryInformationProcess|SetInformationProcess|SetInformationThread)"
    r"|Ob(?:GetObjectSecurity|ReleaseObjectSecurity|OpenObjectByName)"
    r"|Rtl(?:MapGenericMask|EqualLuid)"
    r"|(?:Zw|Rtl)\w*(?:Security(?:Descriptor|Object)|AccessToken|AccessCheck)"
    r"|Io(?:RegisterFileSystem|UnregisterFileSystem|RegisterFsRegistrationChange"
    r"|UnregisterFsRegistrationChange|RegisterFileSystemRecognizer|SetFileOrigin"
    r"|CheckShareAccess|SetShareAccess|UpdateShareAccess|RemoveShareAccess"
    r"|CreateStreamFileObject\w*|FastQueryNetworkAttributes|QueryFileDosDeviceName"
    r"|GetFileObjectGenericMapping|CancelFileOpen|MakeAssociatedIrp)"
    r"|Mm(?:CanFileBeTruncated|DoesFileHaveUserWritableReferences|FlushImageSection"
    r"|GetFileNameForSection|SetAddressRangeModified))"
)

# Source implementations with a reduced contract, beyond the opt-in tables.
# The testing record identifies the source and the limitation for each group.
PARTIAL_VMM = {
    "DbgPrintEx", "HalGetBusData", "HalGetBusDataByOffset", "HalSetBusData", "HalSetBusDataByOffset",
    "HalGetInterruptVector", "HalTranslateBusAddress", "IoRaiseInformationalHardError",
    "IoSetHardErrorOrVerifyDevice",
    "KeSetTargetProcessorDpc", "MmAllocateContiguousMemorySpecifyCache", "MmFreeContiguousMemorySpecifyCache",
    "PsGetCurrentProcess",
}
PARTIAL_HOST = {
    "DbgPrintEx", "vDbgPrintEx", "vDbgPrintExWithPrefix", "DbgBreakPointWithStatus", "KdDisableDebugger", "KdEnableDebugger",
    "KeAcquireInStackQueuedSpinLock", "KeAcquireInStackQueuedSpinLockAtDpcLevel",
    "KeReleaseInStackQueuedSpinLock", "KeReleaseInStackQueuedSpinLockFromDpcLevel", "KeSetImportanceDpc",
    "MmAllocateContiguousMemorySpecifyCache", "MmFreeContiguousMemorySpecifyCache",
}


def extra_names(libraries):
    floor = wdm.surface(libraries / "wdm.lib")
    return sorted((module.lower(), name) for module, name in
                  (wdm.surface(libraries / "ntoskrnl.lib") | wdm.surface(libraries / "hal.lib")) - floor)


def declarations(path, names):
    """Read declaration spellings and x86 aliases with their original line numbers."""
    content = COMMENTS.sub(lambda match: "\n" * match[0].count("\n") or " ",
                           path.read_text(encoding="latin-1"))
    refs = {}
    for number, line in enumerate(content.split("\n"), 1):
        macro = MACRO.match(line)
        if macro:
            if macro[1] in names:
                refs.setdefault(macro[1], (2, number))
            # Some x86 imports appear only as the backing name of a WDM macro.
            alias = re.fullmatch(r"\s+(\w+)\s*", macro[2])
            if alias and alias[1] in names:
                refs.setdefault(alias[1], (2, number))
            continue
        # XP prototypes start in column one. This excludes calls in inline bodies.
        found = FUNCTION.match(line) or DATA.match(line)
        if found and found[1] in names:
            # Prefer the x86 NTKERNELAPI data declaration to the earlier
            # pointer indirections for the Alpha and IA64 versions.
            rank = 0 if "NTKERNELAPI" in line else 1
            refs[found[1]] = min(refs.get(found[1], (rank, number)), (rank, number))
    return {name: number for name, (_, number) in refs.items()}


def classify(pairs, headers):
    names = {match[1] if (match := FASTCALL.fullmatch(name)) else name for _, name in pairs}
    refs = [(path.name, declarations(path, names)) for path in headers]
    for module, name in pairs:
        decorated = FASTCALL.fullmatch(name)
        spelling = decorated[1] if decorated else name
        hits = [f"{header}:{lines[spelling]}" for header, lines in refs if spelling in lines]
        wdm_declared = spelling in refs[0][1]
        ddk_eligible = spelling in refs[1][1] and not EXCLUDED.match(spelling)
        yield (module, name), USABLE if wdm_declared or ddk_eligible else OTHER, " ".join(hits) or "-"


def driver_demand(folder):
    """Index regular imports by module and name, counting distinct image bytes once."""
    seen = set()
    demand = defaultdict(list)
    skipped = []
    for path in sorted(folder.rglob("*"), key=lambda p: p.as_posix().lower()):
        if not path.is_file() or path.suffix.lower() != ".sys":
            continue
        data = path.read_bytes()
        digest = hashlib.sha256(data).digest()
        if digest in seen:
            continue
        seen.add(digest)
        label = path.relative_to(folder).as_posix()
        pe = struct.unpack_from("<I", data, 0x3c)[0] if len(data) >= 64 and data[:2] == b"MZ" else 0
        if not pe or data[pe:pe + 6] != b"PE\0\0\x4c\x01":
            skipped.append(label)
            continue
        try:
            imports = check_nt_imports.imports(path, kit_image=False)
        except (ValueError, struct.error) as error:
            raise ValueError(f"{label}: {error}") from error
        for module in MODULES:
            for name in imports.get(module, ()):
                demand[module, name].append(label)
    return demand, len(seen) - len(skipped), skipped


def source_tables(paths, kinds):
    result = {}
    for path in paths:
        body = path.read_text(encoding="ascii")
        for kind, table, entries in wdm.TABLE.findall(body):
            if kind in kinds:
                result[table] = set(wdm.ENTRY.findall(entries))
    return result


def nt_cover(pairs, exports):
    """Apply hexport.c's module-specific precedence for each NT baseline."""
    paths = sorted((wdm.SRC / "host").glob("*.c")) + wdm.shared_files("host")
    tables = source_tables(paths, wdm.HOST_KINDS)
    common_first = tables["halBusData"]
    native_first = common_first.union(*(tables[n] for n in (
        "WhIo120Override", "WhRegistryOverride", "WhKernelOverride", "WhMdlOverride",
        "WkSdExports", "WhPsCreateOverride", "WhFsdOverride")))
    common_last = set().union(*(tables[n] for n in (
        "WhHalFallback", "WhKernelFallback", "WhKernelFallback4", "WkRtlExports", "WkExtExports")))
    hal_last = common_last | tables["WhKernelOverride"]
    native_last = common_last.union(*(tables[n] for n in (
        "WhFileFallback", "WhKernelFallback2", "WhKernelFallback3", "WhKernelFallback5", "WhKernelFallbackWdf", "WkSvcExports")))
    result = {}
    for column, system in zip(BACKENDS[1:5], host_resolve.SYSTEMS):
        folder = exports / system
        kernel = folder / "ntoskrnl.exe"
        if not kernel.is_file():
            kernel = folder / "NTOSKRNL.EXE"
        hal = folder / "hal.dll"
        if not hal.is_file():
            hal = folder / "HAL.DLL"
        own_kernel = host_resolve.pe_exports(kernel)
        own = own_kernel | host_resolve.pe_exports(hal)
        first = native_first.copy()
        if system != "nt40":
            first |= tables["WhExactInterlocked"] | tables["WhNt3Formats"] | tables["WhNt3IrpOverride"]
        data = kernel.read_bytes()
        audit = host_resolve.audit_fallbacks(system, own, own_kernel, data)
        region_overrides, _ = host_resolve.critical_region_overrides(system, own, data)
        last = native_last.copy()
        if {"ObOpenObjectByPointer", "ZwQuerySecurityObject"} <= own:
            last |= tables["WhSecurityFallback"]

        rows = {}
        for module, name in pairs:
            is_kernel = module == "ntoskrnl.exe"
            if is_kernel and name == "_except_handler3" and name in tables["WhSehSet"]:
                rows[module, name] = "exact"  # this import activates the loader's SEH set
            elif is_kernel and name in tables["WhApcExports"]:
                rows[module, name] = "partial"  # kernel identity and startup probe
            elif name in region_overrides:
                rows[module, name] = region_overrides[name]
            elif name in (first if is_kernel else common_first):
                rows[module, name] = supplied_status(name, PARTIAL_HOST)
            elif name in own:
                rows[module, name] = "system"
            elif is_kernel and name in audit:
                rows[module, name] = supplied_status(name, PARTIAL_HOST) if audit[name] else "missing"
            elif is_kernel and name in tables["WhApproximateExports"]:
                rows[module, name] = "partial"
            elif name in (last if is_kernel else hal_last):
                rows[module, name] = supplied_status(name, PARTIAL_HOST)
            elif is_kernel and name in tables["WhSehSet"]:
                rows[module, name] = "partial"  # only alongside _except_handler3
            else:
                rows[module, name] = "missing"
        result[column] = rows
    return result


def native_cover(pairs, *, before_remove_lock_option=False, before_mdl_overrides=False, replacements=True,
                 first_edition_later=True):
    """Use the same binding sets as the supplement generator and the 2000 stubs."""
    path = Path(native_surface.NATIVE)
    rows = mkw120sys.read_native(path)
    exports = mkw120sys.exports(rows)
    if replacements:
        exports.append(mkw120sys.SNPRINTF)
    bindings = mkw120sys.binding_sets(rows, exports)
    states = {(row["Module"].lower(), row["Name"]): row for row in rows}
    catalogs = wdm.SRC.parent / "scripts" / "imports" / "systems"
    data_aliases = (wdm.SRC / "installer" / "wkw120list-xp98.txt").read_text(encoding="ascii").splitlines()
    have_data_alias = any(line.split() == ["ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", mkw120sys.DATA_EXPORT]
                          for line in data_aliases)
    own = native_surface.read_2k(catalogs)
    for system in ("w98fe", "w98se", "me"):
        own[system] = {(path.stem, name) for path in (catalogs / system).glob("*.exp")
                       for name in path.read_text(encoding="ascii").splitlines()
                       if name and not name.startswith("#")}
    result = {}
    for column, catalog in zip(BACKENDS[5:], ("w98fe", "w98se", "me", *native_surface.BUILDS_2K)):
        family = {"w98fe": "98 FE", "w98se": "98 SE", "me": "ME"}.get(catalog, "2000")
        default, opted, _, _ = bindings[family]
        coverage = {}
        for module, name in pairs:
            key = module, name
            if family == "2000" and module == "ntoskrnl.exe" and name in mkw120stub.OVERRIDE_NAMES:
                if name in mkw120stub.MDL_MAP_OVERRIDES:
                    status = "system" if before_mdl_overrides else "partial"
                else:
                    status = "exact"
            elif key == ("ntoskrnl.exe", mkw120sys.SNPRINTF) and name in default:
                status = "exact"
            elif (native_surface.stem(module), name) in own[catalog]:
                status = "system"
            elif family != "2000" and have_data_alias and key == ("ntoskrnl.exe", mkw120sys.DATA_EXPORT):
                status = "exact"  # generated DATA export and native import alias
            elif name in default and key in states:
                status = states[key]["State " + family]
            elif name in opted and key in states and not (
                    before_remove_lock_option and family != "2000" and
                    name == mkw120sys.wkw120list.REMOVE_LOCK_WAIT):
                status = "partial"
            else:
                status = "missing"
            if (catalog == "w98fe" and not first_edition_later and status != "system"
                    and name in mkw120sys.wkw120list.FIRST_EDITION_LATER):
                status = "missing"
            coverage[key] = status
        result[column] = coverage
    return result


def coverage(pairs, nt):
    result = nt_cover(pairs, nt)
    result.update(native_cover(pairs))
    default, opted = wdm.vmm_names(), wdm.vmm_names(opted=True)
    result[BACKENDS[0]] = {(module, name): supplied_status(name, PARTIAL_VMM) if name in default else
                          "partial" if name in opted else "missing" for module, name in pairs}
    return result


def supplied_status(name, reduced):
    return "partial" if name in reduced else "exact"


def write_csv(path, columns, rows):
    with path.open("w", encoding="ascii", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(columns)
        writer.writerows(rows)


def check(path, expected_rows=XP_ROWS):
    """Validate the audit receipt without requiring any of the proprietary inputs."""
    with path.open(encoding="ascii", newline="") as stream:
        reader = csv.DictReader(stream)
        if reader.fieldnames != list(COLUMNS):
            return ["unexpected XP surface columns"], 0
        rows = list(reader)
    errors, seen = [], set()
    demanded = 0
    for row in rows:
        name, library = row["name"], row["library"]
        key = library, name
        if not name or library not in LIBRARIES.values() or key in seen:
            errors.append(f"{library}!{name}: invalid or duplicate name")
        seen.add(key)
        count = row["demand count"]
        drivers = row["drivers"].split("|") if row["drivers"] else []
        if not count or not count.isdecimal() or int(count) != len(set(drivers)) or "" in drivers:
            errors.append(f"{name}: invalid demand count or driver list")
            continue
        if row["class"] not in (USABLE, OTHER):
            errors.append(f"{name}: missing or invalid class")
        if row["class"] == USABLE:
            if not row["header ref"] or row["header ref"] == "-":
                errors.append(f"{name}: missing header reference")
            demanded += int(count) > 0
        if None in row or any(row[b] not in STATUS for b in BACKENDS):
            errors.extend(f"{name}: missing or invalid {b} status" for b in BACKENDS if row[b] not in STATUS)
            if None in row:
                errors.append(f"{name}: extra fields")
    if len(rows) != expected_rows:
        errors.append(f"XP surface has {len(rows)} rows, expected {expected_rows}")
    return errors, demanded


def results(path):
    with path.open(encoding="ascii", newline="") as stream:
        rows = list(csv.DictReader(stream))
    usable = [r for r in rows if r["class"] == USABLE]
    demanded = sorted((r for r in usable if int(r["demand count"])),
                      key=lambda r: (-int(r["demand count"]), r["name"], r["library"]))
    return len(rows), len(usable), demanded


def worklist(path, output, limit):
    total, usable, demanded = results(path)
    print(f"Extra names {total}, WDM-usable {usable}, demanded {len(demanded)}")
    entries = []
    for backend in BACKENDS:
        tally = Counter(row[backend] for row in demanded)
        print(f"{backend}: " + ", ".join(f"{status} {tally[status]}" for status in STATUS))
        gaps = [r for r in demanded if r[backend] in ("partial", "missing")]
        entries.extend((backend, r["name"], r["library"], r["demand count"], r[backend]) for r in gaps)
        if limit:
            for row in gaps[:limit]:
                print(f"  {row['demand count']:>3}  {row[backend]:7}  {row['name']}")
    if output:
        write_csv(output, ("backend", "name", "library", "demand count", "status"), entries)


def audit(args):
    pairs = extra_names(args.libraries)
    demand, images, skipped = driver_demand(args.drivers)
    if not pairs or not images or not demand:
        raise ValueError("audit inputs supplied no library names or driver imports")
    by_backend = coverage(pairs, args.nt)
    headers = (args.wdm_h, args.ntddk_h, args.ntifs_h)
    write_csv(args.out, COLUMNS, (
        (name, LIBRARIES[module], kind, ref, len(demand[key]),
         *(by_backend[b][key] for b in BACKENDS), "|".join(demand[key]))
        for key, kind, ref in classify(pairs, headers) for module, name in [key]))
    if args.imports:
        write_csv(args.imports, ("module", "name", "demand count", "drivers"), (
            (module, name, len(drivers), "|".join(drivers))
            for (module, name), drivers in sorted(demand.items())))
    print(f"{images} distinct x86 driver images, {len(skipped)} distinct non-x86 or non-PE32 files")
    for label in skipped:
        print(f"  skipped {label}")
    for module in MODULES:
        print(f"{module}: {sum(m == module for m, _ in demand)} imported names")


def selftest():
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        headers = [root / h for h in ("wdm.h", "ntddk.h", "ntifs.h")]
        headers[0].write_text("/*\nFake(\n*/\n#define Foo ExfFoo\nvoid\nIoTest (\n    int Arg);\n"
                              "VOID SeAccessCheck(VOID);\n", encoding="ascii")
        headers[1].write_text("extern void *Data;\nVOID CcTest(VOID);\nVOID SeTest(VOID);\n", encoding="ascii")
        headers[2].write_text("VOID FsOnly(VOID);\n", encoding="ascii")
        names = ["Fake", "@ExfFoo@4", "IoTest", "Data", "CcTest", "FsOnly", "SeAccessCheck", "SeTest"]
        rows = list(classify([("ntoskrnl.exe", n) for n in names], headers))
        assert [r[1:] for r in rows] == [
            (OTHER, "-"), (USABLE, "wdm.h:4"), (USABLE, "wdm.h:6"),
            (USABLE, "ntddk.h:1"), (OTHER, "ntddk.h:2"), (OTHER, "ntifs.h:1"),
            (USABLE, "wdm.h:8"), (OTHER, "ntddk.h:3")]
        libs = [root / lib for lib in ("wdm.lib", "ntoskrnl.lib", "hal.lib")]
        wdm._library(libs[0], [("NTOSKRNL.EXE", "Floor")])
        wdm._library(libs[1], [("NTOSKRNL.EXE", "Floor"), ("NTOSKRNL.EXE", "Extra")])
        wdm._library(libs[2], [("HAL.DLL", "Extra")])
        assert extra_names(root) == [("hal.dll", "Extra"), ("ntoskrnl.exe", "Extra")]
        path = root / "surface.csv"
        valid = ["Name", "ntoskrnl.lib", USABLE, "wdm.h:1", 1, *(["missing"] * len(BACKENDS)), "driver.sys"]
        write_csv(path, COLUMNS, [valid])
        assert check(path, 1) == ([], 1)
        for index, message in ((2, "class"), (4, "demand count"), (5, BACKENDS[0]), (-2, BACKENDS[-1])):
            row = valid.copy()
            row[index] = ""
            write_csv(path, COLUMNS, [row])
            assert any(message in error for error in check(path, 1)[0])
        write_csv(path, COLUMNS, [valid, valid])
        assert any("duplicate" in error for error in check(path, 1)[0])
        write_csv(path, COLUMNS, [])
        assert any("expected 1" in error for error in check(path, 1)[0])

        make_pe = runpy.run_path(str(wdm.SRC.parent / "scripts" / "check-imports.py"))["make_pe"]
        image = make_pe({"NTOSKRNL.EXE": ["Name", "Name"], "HAL.DLL": ["Name"],
                         "NDIS.SYS": ["Name", 10], "other.sys": ["Name"]})
        for label in ("driver.sys", "duplicate.sys"):
            (root / label).write_bytes(image)
        (root / "second.SYS").write_bytes(make_pe({"NTOSKRNL.EXE": ["Name"]}))
        (root / "dos.sys").write_bytes(b"MZ")
        imports, count, skipped = driver_demand(root)
        assert count == 2 and skipped == ["dos.sys"]
        assert imports["ntoskrnl.exe", "Name"] == ["driver.sys", "second.SYS"]
        assert imports["hal.dll", "Name"] == imports["ndis.sys", "#10"] == ["driver.sys"]
        assert not any(module == "other.sys" for module, _ in imports)

        irp_names = host_resolve.host_table("WhNt3IrpOverride")
        assert "IoMakeAssociatedIrp" in irp_names
        irp_keys = [("ntoskrnl.exe", name) for name in sorted(irp_names)]
        for system in host_resolve.SYSTEMS:
            folder = root / system
            folder.mkdir()
            wdm._pe_exports(folder / "ntoskrnl.exe", ["Native", "HalGetBusData", *sorted(irp_names)])
            wdm._pe_exports(folder / "hal.dll", [])
        names = [("hal.dll", "Native"), ("hal.dll", "HalGetBusData"),
                 ("hal.dll", "KeAcquireInStackQueuedSpinLock"), ("ntoskrnl.exe", "NoExport")]
        for backend, statuses in nt_cover(names + irp_keys, root).items():
            assert [statuses[key] for key in names] == ["system", "exact", "partial", "missing"]
            assert all(statuses[key] == ("system" if backend == "NT 4.0" else "exact") for key in irp_keys)
        key = ("ntoskrnl.exe", mkw120sys.DATA_EXPORT)
        native = native_cover([key])
        assert native["98 FE"][key] == "exact" and native["2000 SP4"][key] == "system"
    print("xp_surface selftest passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="mode", required=True)
    generate = sub.add_parser("audit")
    for name in ("libraries", "drivers", "nt", "wdm-h", "ntddk-h", "ntifs-h"):
        generate.add_argument("--" + name, type=Path, required=True)
    generate.add_argument("--out", type=Path, default=SURFACE)
    generate.add_argument("--imports", type=Path)
    listing = sub.add_parser("worklist")
    listing.add_argument("--surface", type=Path, default=SURFACE)
    listing.add_argument("--out", type=Path)
    listing.add_argument("--top", type=int, default=0)
    verify = sub.add_parser("levelcheck")
    verify.add_argument("--surface", type=Path, default=SURFACE)
    verify.add_argument("--inventory", action="store_true", help="verify the staged binding inventory only")
    sub.add_parser("selftest")
    args = parser.parse_args()
    if args.mode == "audit":
        audit(args)
    elif args.mode == "worklist":
        worklist(args.surface, args.out, args.top)
    elif args.mode == "selftest":
        selftest()
    else:
        from wdxp_step13_manifest import completion

        try:
            complete = completion(args.surface, details=not args.inventory)
        except AssertionError as error:
            print(f"levelcheck XP: FAIL {error}")
            return 1
        if not complete and not args.inventory:
            print("levelcheck XP: FAIL final readiness requires complete default and opted-in surfaces")
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
