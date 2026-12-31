# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate INF converter import profiles.

Bindings override everything, including negative entries. Only the SP4
catalog is used for the 2000 profile. The 98-family NDIS catalogs are
inferred; the module-qualified kernel and HAL catalogs take precedence
over the unqualified NTKERN strings (which are kept under ntkern.vxd).
XP surface rows describe XP native names and NT 3.x/4.0 availability.
The 466 base bindings come from the XP WDK's WDM import library, the
part subtracted before recording the XP surface (record 0063).
A positive provider entry can fill a gap in that surface, never replace
a positive native or default binding. Definition-file entries
without an explicit alias describe undecorated MSVC stdcall exports.
"""
import argparse
import csv
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import wkw120list  # noqa: E402


ROOT = Path(__file__).resolve().parents[2]

SURFACE = Path("docs/testing/wdm-120-surface")
SYSTEMS = Path("scripts/imports/systems")
PROFILES = ("nt31", "nt35", "nt351", "nt4", "w95", "w95osr2",
            "w98", "w98se", "me", "w2k", "xp")
PROFILE_NAMES = ("NT 3.1", "NT 3.50", "NT 3.51", "NT 4.0", "95 retail",
                 "95 OSR2", "98 FE", "98 SE", "Me", "2000 SP4")
HOST = Path("src/host/hwdm600.c")
HKERNEL = Path("src/host/hkernel.c")
HKERNEL2 = Path("src/host/hkernel2.c")
WDM600 = Path("src/installer/wkw120list-600.txt")
WKW120_LIST = Path("src/installer/wkw120list.py")
WDM600_TABLE = Path("src/kernel/wdm600.c")
DEFS = tuple(Path("src") / f"{name}.def" for name in (
    "kernel/usbd", "kernel/ks",
    "kernel/portcls", "kernel/portcls95", "kernel/stream"))
CNG_DEF = Path("src/kernel/rdccng.def")
# WDMHOST.SYS's class-module tables (src/host/hexport.c looks them up by
# module name) and the AVStream rows its KS table includes.
HOST_CLASS_TABLES = ((Path("src/host/pcadapter.c"), "WhPortClsExports", "portcls.sys"),
                     (Path("src/host/hksusb.c"), "WhKsExports", "ks.sys"))
AVS_EXPORTS = Path("src/kernel/ks_avstream_exports.inc")
BINDINGS = SURFACE / "xp-step13-bindings.csv"
XP = SURFACE / "xp-surface.csv"
W95_LOADER = Path("src/kernel/vxd_loader.c")
# WMILIB.SYS's routines, which both loaders answer (design record 0213).
WMILIB = Path("src/kernel/wdmwmilib.c")
W95_ACCESS = Path("src/kernel/vxd_xpaccess.h")
W95_SECTION = Path("src/kernel/vxd_section.c")
W95_KMDF = Path("src/kernel/wdmkmdf.c")
XP_DATA = Path("src/kernel/wdxpdata.h")
# WkLoaderLookup in vxd_loader.c answers these before win95RefusedImport.
# RtlWalkFrameChain needs the WDM opt-in and WkSehNarrowed.
W95_EARLY = {"MmMapVideoDisplay", "MmUnmapVideoDisplay", "RtlWalkFrameChain"}
W95_EXPORTS = (
    (Path("src/kernel/vxd_hio.c"), "WkIoExports"),
    (W95_LOADER, "kernelExports"),
    (Path("src/kernel/vxd_obj.c"), "WkObjectExports"),
    (Path("src/kernel/vxd_sched.c"), "WkSchedExports"),
    (Path("src/kernel/vxd_sync.c"), "WkSyncExports"),
)


def read(path):
    return (ROOT / path).read_text(encoding="ascii")


def w95_hal_refusals(loader):
    loader = re.sub(r"/\*.*?\*/|//[^\n]*", "", loader, flags=re.S)
    lookup = re.search(r"^PVOID WkLoaderLookup\([^\n]*\)\s*\{(.*?)^\}",
                       loader, re.M | re.S)
    names = set()
    if lookup:
        # Match literal-name guards for a direct NULL, a ternary that
        # requires !halModule, or a block with an early HAL refusal.
        guards = re.findall(
            r"\bif\s*\(([^;{}]*?)\)\s*"
            r"(?:return\s+(?:NULL|[^;{}?]*!\s*halModule\b[^;{}?]*"
            r"\?[^;{}]*:\s*NULL)\s*;"
            r"|\{\s*if\s*\(\s*halModule\b[^;{}]*?\)\s*return\s+NULL\s*;)",
            lookup[1])
        for guard in guards:
            names.update(re.findall(r'\bsame\s*\(\s*name\s*,\s*"([^"]+)"\s*\)', guard))
    if not names:
        raise ValueError("No HAL refusals found in WkLoaderLookup")
    return names


def rows(path):
    return csv.DictReader(read(path).splitlines())


def defines(path):
    for line in read(path).splitlines():
        if line.startswith((" ", "\t")) and line.strip():
            name = line.strip().split("=", 1)[0].split()[0]
            if name.startswith('"'):
                yield name.strip('"')
            else:
                yield re.sub(r"@\d+$", "", name)


def table_names(path, table, sentinel, data=False):
    source = read(path).replace("\\\n", "")
    source = re.sub(r"""/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'""",
                    lambda match: " " + "\n" * match[0].count("\n")
                    if match[0].startswith("/") else match[0], source, flags=re.S)
    body = re.search(rf"\b{table}\[\] = \{{(.*?)\}};", source, re.S)
    if body is None:
        raise ValueError(f"Missing {table} in {path}")
    if re.search(r"^\s*#", body[1], re.M):
        raise ValueError(f"Preprocessor directive in {table} in {path}")
    entries = body[1]
    if sentinel:
        entries, end, tail = entries.partition(sentinel)
        if not end or tail.strip():
            raise ValueError(f"Invalid terminator for {table} in {path}")
    cast = r"(?:\(PVOID\)\s*|\(void \*\)\s*(?:&\s*)?)"
    if data:
        cast = r"(?:\(PVOID\)\s*)?(?:&\s*)?"
    entry = re.compile(rf'\{{\s*"([A-Za-z_]\w*)"\s*,\s*{cast}[A-Za-z_]\w*\s*\}}\s*,')
    names = entry.findall(entries)
    if len(names) != len(re.findall(r'\{\s*"', entries)) or entry.sub("", entries).strip():
        raise ValueError(f"Unrecognized entry in {table} in {path}")
    if not names:
        raise ValueError(f"Empty {table} in {path}")
    if len(set(names)) != len(names):
        raise ValueError(f"Duplicate entry in {table} in {path}")
    return set(names)


def host_class_names(path, table):
    """The names of one of WDMHOST.SYS's class-module tables: its E(name)
    and X(name) rows, its { "name", address } rows and, in the KS table,
    the WK_AVS_EXPORT rows of the AVStream map it includes."""
    source = re.sub(r"/\*.*?\*/", " ", read(path), flags=re.S)
    body = re.search(rf"\b{table}\[\] = \{{(.*?)\{{ NULL, NULL \}}\s*\}};", source, re.S)
    if body is None:
        raise ValueError(f"Missing {table} in {path}")
    entries = body[1]
    names = re.findall(r"\b[EX]\((\w+)\)", entries)
    names += re.findall(r'\{\s*"(\w+)"\s*,', entries)
    for include in re.findall(r'^\s*#include "([^"]+)"', entries, re.M):
        if Path(include).name != AVS_EXPORTS.name:
            raise ValueError(f"Unexpected include {include} in {table} in {path}")
        rows_text = re.sub(r"/\*.*?\*/", " ", read(AVS_EXPORTS), flags=re.S)
        names += re.findall(r"\bWK_AVS_EXPORT\(\s*\w+\s*,\s*\w+\s*,\s*(\w+)\s*,", rows_text)
    rest = re.sub(r"\b[EX]\(\w+\)|\{\s*\"\w+\"\s*,[^}]*\}|^\s*#.*$", "", entries, flags=re.M)
    if rest.replace(",", "").strip():
        raise ValueError(f"Unrecognized entry in {table} in {path}: {rest.strip()[:60]}")
    if not names or len(set(names)) != len(names):
        raise ValueError(f"Empty or duplicate {table} in {path}")
    return set(names)


def build():
    names = {}
    # Older hosts have no native ndis.sys provider for these images.
    covered = {"ndis.sys": (1 << len(PROFILES)) - 1}
    inputs = {BINDINGS, XP, WDM600, WKW120_LIST, WDM600_TABLE,
              W95_ACCESS, W95_SECTION, W95_KMDF, XP_DATA, HOST, CNG_DEF, *DEFS}

    def put(profiles, mod, name, code, priority):
        columns = names.setdefault((mod, name), {})
        for profile in profiles:
            covered[mod] = covered.get(mod, 0) | 1 << PROFILES.index(profile)
            if priority > columns.get(profile, (-1, ""))[0]:
                columns[profile] = priority, code

    old = PROFILES[:4]
    pre98 = PROFILES[:6]
    for path in sorted((ROOT / SYSTEMS).glob("*/*.exp")):
        profile = {"w98fe": "w98", "w98se": "w98se", "me": "me",
                   "w2k-sp4": "w2k", "xp-x86": "xp"}.get(path.parent.name)
        if profile is None:
            continue
        # XP SP3's kernel and HAL come from the surface below; its own NDIS.SYS
        # and USBD.SYS tables, which the import allow lists use, from here.
        if profile == "xp" and path.stem not in ("ndis", "usbd"):
            continue
        stem = path.stem
        inputs.add(path.relative_to(ROOT))
        mod = {"ntoskrnl": "ntoskrnl.exe", "hal": "hal.dll",
               "ntkern": "ntkern.vxd"}.get(stem, stem + ".sys")
        # Empty catalogs mark names as missing for this profile.
        covered[mod] = covered.get(mod, 0) | 1 << PROFILES.index(profile)
        for name in path.read_text(encoding="ascii").split():
            put((profile,), mod, name, "N", 40)

    # Where the system has no WMILIB.SYS, the loaders look its names up in
    # WkWmiLookup: that routine is the list.
    inputs.add(WMILIB)
    lookup = read(WMILIB).split("void *NTAPI WkWmiLookup(const char *name)", 1)[1]
    wmi = re.findall(r'\bsameName\(name, "(Wmi\w+)"\)', lookup)
    if not wmi:
        raise ValueError("No names found in WkWmiLookup")
    for name in wmi:
        put(PROFILES[:6], "wmilib.sys", name, "W", 30)

    for row in rows(XP):
        mod = {"hal.lib": "hal.dll", "ntoskrnl.lib": "ntoskrnl.exe"}[row["library"]]
        for profile, column in zip(old, PROFILE_NAMES):
            code = {"system": "N", "exact": "W"}.get(row[column], "M")
            put((profile,), mod, row["name"], code, 30 if code != "M" else 0)
        put(("xp",), mod, row["name"], "N", 30)

    # XP has no _chkstk export to put in the surface above. WDMHOST supplies it.
    inputs.add(HKERNEL)
    put(old, "ntoskrnl.exe", "_chkstk", "W", 30)

    wdm600 = sorted(name for name in read(WDM600).splitlines()
                    if name and not name.startswith("#"))
    for name in wdm600:
        put(PROFILES[6:9], "ntoskrnl.exe", name, "V", 20)
    # The record 0083 additions must be in Wk600Exports. Keep their
    # WDM 6.00 option cells ahead of the 95 stage-table fill below.
    table600 = read(WDM600_TABLE).split("Wk600Exports[] = {", 1)[1].split("{ 0, 0 }", 1)[0]
    vmm_table = set(re.findall(r'\{ "([^"]+)", (?:\(PVOID\)|&\w+)', table600))
    for name in wkw120list.SECTION10_600 + wkw120list.SECTION11_600:
        if name not in vmm_table:
            raise ValueError("record 0083 name missing from Wk600Exports: " + name)
        put(PROFILES[4:6], "ntoskrnl.exe", name, "V", 20)
    # Phase 1 adds two names to 95's own stage-2 tables.
    for name in ("IoUnregisterPlugPlayNotificationEx", "ObDereferenceObjectDeferDelete"):
        put(PROFILES[4:6], "ntoskrnl.exe", name, "V", 20)
    host = read(HOST)
    table = host.split("WhWdm600Exports[] = {", 1)[1].split("{ NULL, NULL }", 1)[0]
    host_names = re.findall(r'\bE\("([^"]+)"', table)
    macro = "WH600_KMDF_EXPORTS"
    for path in (ROOT / HOST.parent).glob("*.h"):
        if f"#define {macro}(" in path.read_text(encoding="ascii"):
            inputs.add(path.relative_to(ROOT))
            definition = re.search(rf"#define {macro}\((\w+)\)([^\n]*(?:\n[^\n]*)*?)"
                                   r"(?<!\\)\n", path.read_text(encoding="ascii"))
            parameter, body = definition.groups()
            host_names.extend(re.findall(rf"\b{parameter}\((\w+),", body))
            break
    else:
        raise ValueError(f"Missing {macro}")
    # Some 6.00 names already have a default binding. The profile records
    # availability, even when selecting 6.00 changes the implementation.
    inputs.add(HKERNEL2)
    fallback3 = read(HKERNEL2).split("WhKernelFallback3[] = {", 1)[1].split("{ NULL, NULL }", 1)[0]
    default_names = set(re.findall(r'\bE\("([^"]+)"', fallback3))
    # The NT 4.0 6.00 forms report a failed operation. They do not fill
    # the held default and XP tiers in the step 13 inventory.
    reason_callbacks = table_names(WDM600_TABLE, "Wk95ReasonExports", "{ NULL, NULL }")
    if not reason_callbacks.issubset(host_names):
        raise ValueError("Windows 95 reason callback names do not match the NT host table")
    for name in host_names:
        if name in reason_callbacks:
            put(("nt4",), "ntoskrnl.exe", name, "V", 51)
        elif name == "ExSetResourceOwnerPointerEx":
            # NT 3.50 and 3.51 own their resources but have no native setter.
            put(("nt31", "nt4"), "ntoskrnl.exe", name, "V", 20)
        elif name in ("KeSaveExtendedProcessorState", "KeRestoreExtendedProcessorState"):
            # Only on the kernels the host can identify, and not on NT 4.0,
            # whose own pair loses the register stack (record 0218).
            put(("nt31", "nt35", "nt351"), "ntoskrnl.exe", name, "C", 20)
        elif name == "CmKeyObjectType":
            # Only on the kernels the host can identify (record 0218).
            put(old, "ntoskrnl.exe", name, "C", 20)
        elif name in default_names:
            put(old, "ntoskrnl.exe", name, "W", 25)
        else:
            put(old, "ntoskrnl.exe", name, "V", 20)

    for path, mod, profiles in zip(
            DEFS, ("usbd.sys", "ks.sys", "portcls.sys", "portcls.sys", "stream.sys"),
            (pre98, pre98, old, pre98[4:], pre98)):
        for name in defines(path):
            put(profiles, mod, name, "K", 20)
    # On NT 3.1 to 4.0 the converter's route is HOSTCTL install (W16):
    # WDMHOST.SYS answers a hosted image's portcls.sys and ks.sys imports
    # from its own tables (hexport.c), not from the loose stand-ins of the
    # native loader, whose definition files list fewer names (record 0178).
    for path, table, mod in HOST_CLASS_TABLES:
        inputs.add(path)
        if table == "WhKsExports":
            inputs.add(AVS_EXPORTS)
        for name in host_class_names(path, table):
            put(old, mod, name, "K", 20)
    # RDCCNG.SYS serves cng.sys on these profiles only with the WDM 6.00
    # level; on the 98 family the supplement registers it (record 0116).
    for name in defines(CNG_DEF):
        if name.startswith("BCrypt"):
            put(("nt4", "w95", "w95osr2", *PROFILES[6:9]), "cng.sys", name, "V", 20)

    for row in rows(BINDINGS):
        if row["surface"] == "466":
            put(("xp",), row["module"].lower(), row["name"], "N", 50)
        if row["profile"] in PROFILE_NAMES:
            profile = PROFILES[PROFILE_NAMES.index(row["profile"])]
            code = {"native-verified": "N", "exact": "W", "default-retained": "W",
                    "option-only": "O", "held": "M", "conditional": "C"}[row["classification"]]
            put((profile,), row["module"].lower(), row["name"], code, 50)

    # The first edition takes these as Second Edition does (record 0109,
    # section 12), after the step 13 inventory read them held there.
    for (mod, name), columns in names.items():
        if name in wkw120list.FIRST_EDITION_LATER and "w98se" in columns:
            columns["w98"] = columns["w98se"]

    # One processor is every DPC's target; with several the host withholds the
    # name (docs/design/0194, section 2).
    put(("nt31", "nt35"), "ntoskrnl.exe", "KeSetTargetProcessorDpc", "C", 70)

    # The 98 family supplement's own entries (installer/wkw120list.py; it
    # runs on 98 FE, 98 SE and Me, SYSTEMS_98): its diagnostic format
    # replacements are bound by default where NTKERN has no export of the
    # name, and its two version forms are bound only under the option
    # (docs/using/approximate-apis.md, "On 98 and Me"), where the step 13
    # inventory reads them held.
    inputs.add(WKW120_LIST)
    for name in wkw120list.FORMAT_REPLACEMENTS:
        put(PROFILES[6:9], "ntoskrnl.exe", name, "W", 39)
    for name in wkw120list.XP_9X_RTL_VERSION:
        put(PROFILES[6:9], "ntoskrnl.exe", name, "O", 55)

    # Fill gaps in cataloged kernel and HAL imports from the shared 95
    # loader tables. Measured bindings retain priority.
    kernel = "ntoskrnl.exe"
    loader = read(W95_LOADER)
    hal_refused = w95_hal_refusals(loader)
    for path, table in W95_EXPORTS:
        inputs.add(path)
        body = re.search(rf"\bconst (?:WK_)?EXPORT {table}\[\] = \{{(.*?)\}};",
                         read(path), re.S)
        if body is None:
            raise ValueError(f"Missing {table} in {path}")
        for name in re.findall(r'\{ "([^"]+)",', body[1]):
            if (kernel, name) in names:
                put(PROFILES[4:6], kernel, name, "W", 10)
            if name not in hal_refused and ("hal.dll", name) in names:
                put(PROFILES[4:6], "hal.dll", name, "W", 10)

    # Fill the remaining 95 gaps from Wk600Exports, including its 9x
    # block (vxd_lookup.c, WkLoaderLookupWdm). Existing stage-table cells
    # and the record 0083 option cells above take priority.
    for name in vmm_table:
        put(PROFILES[4:6], kernel, name, "V", 5)
    file_names = table_names(W95_LOADER, "Wk95FileExports", "{ NULL, NULL }")
    for name in reason_callbacks | file_names:
        put(PROFILES[4:6], kernel, name, "V", 51)

    # The section table precedes the refusal and supplies even names
    # that have no catalog cell yet (ZwCreateSection).
    section_names = table_names(W95_SECTION, "WkSectionExports", "{ NULL, NULL }")
    for name in section_names:
        put(PROFILES[4:6], kernel, name, "W", 0)
    allowed_early = W95_EARLY | section_names
    early = loader.split("static PVOID win95AddressLimit(", 1)[1]
    early = early.split("if (win95RefusedImport(name))", 1)[0]
    early = re.sub(r'/\*.*?\*/', '', early, flags=re.S)
    earlier_names = set(re.findall(r'\bsame\(name, "([A-Za-z_]\w*)"', early + read(XP_DATA)))
    earlier_names |= table_names(W95_KMDF, "WkKmdfExports", "{ NULL, NULL }", data=True)
    earlier_names |= table_names(WDM600_TABLE, "Wk600VersionExports", "{ NULL, NULL }")

    # The refusal precedes the remaining WDM and stage tables.
    refused = loader.split("static BOOLEAN win95RefusedImport(", 1)[1]
    refused = refused.split("refused[] = {", 1)[1].split("};", 1)[0]
    refused_names = set(re.findall(r'"([A-Za-z_]\w*)"', refused))
    if not refused_names:
        raise ValueError("Empty win95RefusedImport refused table")
    unexpected = (refused_names & earlier_names) - allowed_early
    if unexpected:
        raise ValueError("Windows 95 refusal overlaps an earlier lookup: " + ", ".join(sorted(unexpected)))
    for name in refused_names - allowed_early:
        put(PROFILES[4:6], kernel, name, "M", 60)

    # Runtime prerequisites in WkLoaderLookup and its callees.
    conditions95 = {
        "ExfInterlockedCompareExchange64": "conditional on a CPU with CMPXCHG8B",
        "MmBadPointer": "WDM 6.00 level and a successful address reservation",
        "RtlWalkFrameChain": "WDM 6.00 option and the narrowed SEH setup",
        "PsGetVersion": "conditional on a validated Windows 95 kernel version resource or a WDM version profile",
        "RtlGetVersion": "conditional on Windows 95 version facts or a WDM version profile",
        "RtlVerifyVersionInfo": "conditional on Windows 95 version facts or a WDM version profile",
        "ExRaiseStatus": "conditional on initialized SEH",
        "ExRaiseAccessViolation": "WDM opt-in and initialized SEH",
        "ExRaiseDatatypeMisalignment": "WDM opt-in and initialized SEH",
        "HalAllocateCrashDumpRegisters": "WDM opt-in and a ready crash-dump DMA map",
        # Record 0184: bound at load, served at DISPATCH_LEVEL only.
        "KeSaveFloatingPointState": "served at DISPATCH_LEVEL only, with an x87 and CPUID",
        "KeRestoreFloatingPointState": "served at DISPATCH_LEVEL only, with an x87 and CPUID",
    }
    for name in table_names(W95_ACCESS, "ownedAccessExports", "{ NULL, NULL }"):
        conditions95[name] = "WDM opt-in and the narrowed SEH setup"
    for name in conditions95:
        put(PROFILES[4:6], "hal.dll" if name == "HalAllocateCrashDumpRegisters" else kernel,
            name, "C", 70)

    # The 98 supplement publishes these extra forms when their native
    # prerequisites are available. Scoped and grouped forms have other rules.
    inputs.add(WKW120_LIST)
    excluded = wkw120list.XP98_SCOPED | set(wkw120list.XP98_RANGES) | wkw120list.REFUSED_98
    for mod, name, native_on, over in wkw120list.XP98_FORMS:
        if mod != kernel or (mod, name) not in names or name in excluded:
            continue
        required = [("hal.dll", token[4:]) if token.startswith("hal:") else (kernel, token)
                    for token in over.split() if token != "-"]
        for system, profile in zip(wkw120list.SYSTEMS_98, PROFILES[6:9]):
            if system not in native_on and all(
                    names.get(pair, {}).get(profile, (0, "-"))[1] == "N" for pair in required):
                put((profile,), mod, name, "W", 10)

    modules = sorted(covered)
    yield "/*"
    yield " * Copyright (c) 2026 Retro Driver Consortium."
    yield " * SPDX-License-Identifier: GPL-2.0-or-later"
    yield " * Generated by src/installer/mkdrvnames.py from:"
    for path in sorted(inputs):
        yield f" *   {path.as_posix()}"
    yield " */"
    yield "#ifndef DRVNAMES_H"
    yield "#define DRVNAMES_H"
    yield '#include "infconv_core.h"'
    yield "/* Columns: " + " ".join(PROFILES) + "."
    yield " * N native, W WinWDM, M missing, - no name entry."
    yield " * Options: O approximate WDM 1.20, V WDM 6.00, C conditional, K class module."
    yield " */"
    yield "static const InfConvModule InfNameModules[] = {"
    for mod in modules:
        yield f'    {{ "{mod}", 0x{covered[mod]:03x} }},'
    yield "};"
    yield "static const InfConvName InfNameRows[] = {"
    for (mod, name), columns in sorted(names.items()):
        codes = "".join(columns.get(profile, (0, "-"))[1] for profile in PROFILES)
        yield f'    {{ {modules.index(mod)}, "{name}", "{codes}" }},'
    yield "};"
    yield "static const struct { const char *name, *condition; } InfWin95Conditions[] = {"
    for name, condition in sorted(conditions95.items()):
        yield f'    {{ "{name}", "{condition}" }},'
    yield "};"
    yield "#endif"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, nargs="?",
                        default=ROOT / "src/qa/infconv/drvnames.h")
    args = parser.parse_args()
    args.output.write_bytes(("\r\n".join(build()) + "\r\n").encode("ascii"))


if __name__ == "__main__":
    main()
