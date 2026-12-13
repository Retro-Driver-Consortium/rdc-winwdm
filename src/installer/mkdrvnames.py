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
a positive native or default binding. The NDIS 5 provider takes priority
over NDIS 6 where both provide the same name. Definition-file entries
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
WDM600_SUPPLEMENT = Path("src/w120/wk600nt.c")
WKN6_USBD = Path("src/ndis/wkn6usbd.c")
DEFS = tuple(Path("src") / f"{name}.def" for name in (
    "ndis/wkndis", "ndis/wkndis6", "kernel/usbd", "kernel/ks",
    "kernel/portcls", "kernel/portcls95", "kernel/stream"))
CNG_DEF = Path("src/kernel/rdccng.def")
BINDINGS = SURFACE / "xp-step13-bindings.csv"
XP = SURFACE / "xp-surface.csv"
ADOPT = SURFACE / "ndis51-new.csv"
WKN51 = Path("src/ndis/wkn51.c")
W95_EXPORTS = (
    (Path("src/kernel/vxd_hio.c"), "WkIoExports"),
    (Path("src/kernel/vxd_obj.c"), "WkObjectExports"),
    (Path("src/kernel/vxd_sched.c"), "WkSchedExports"),
)


def read(path):
    return (ROOT / path).read_text(encoding="ascii")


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


# The two switches passed for the routed image by build_msvc.py.
WKN51_ROUTE_DEFINES = {"WK51_ROUTE_9X", "WK51_MDL_TRANSLATION"}
PP_IDENTIFIER = r"[A-Za-z_][A-Za-z_0-9]*"
PP_INTEGER = re.compile(r"[+-]?\s*(0x[0-9a-f]+|0[0-7]*|[1-9][0-9]*)(?:u(?:ll?)?|ll?u?)?", re.I)


def wkn51_condition(condition, macros):
    tokens = iter(re.findall(rf"{PP_IDENTIFIER}|&&|\|\||\S", condition))
    token = next(tokens, None)

    def accept(expected):
        nonlocal token
        if token != expected:
            return False
        token = next(tokens, None)
        return True

    def identifier():
        name = token
        if name is None or not re.fullmatch(PP_IDENTIFIER, name):
            raise ValueError(f"Unsupported WKN51 condition: {condition}")
        accept(name)
        return name

    def macro_value(name, expanding):
        replacement = macros.get(name)
        if replacement is None:
            return False
        if name in expanding:
            raise ValueError(f"Cyclic WKN51 macro alias: {name}")
        number = PP_INTEGER.fullmatch(replacement)
        if number:
            return bool(re.search(r"[1-9a-fA-F]", number[1]))
        if re.fullmatch(PP_IDENTIFIER, replacement):
            return macro_value(replacement, expanding | {name})
        raise ValueError(f"Unsupported WKN51 condition: {condition} (value of {name})")

    def unary():
        if accept("!"):
            return not unary()
        if accept("("):
            value = disjunction()
            if accept(")"):
                return value
            raise ValueError(f"Unsupported WKN51 condition: {condition}")
        if accept("defined"):
            parenthesized = accept("(")
            name = identifier()
            if parenthesized and not accept(")"):
                raise ValueError(f"Unsupported WKN51 condition: {condition}")
            return name in macros
        if accept("0"):
            return False
        if accept("1"):
            return True
        return macro_value(identifier(), set())

    def conjunction():
        value = unary()
        while accept("&&"):
            right = unary()
            value = value and right
        return value

    def disjunction():
        value = conjunction()
        while accept("||"):
            right = conjunction()
            value = value or right
        return value

    value = disjunction()
    if token is not None:
        raise ValueError(f"Unsupported WKN51 condition: {condition}")
    return value


def wkn51_routed_lines(source):
    macros = dict.fromkeys(WKN51_ROUTE_DEFINES, "1")
    active = True
    stack = []
    for line in source.splitlines():
        directive = re.match(r"^\s*#\s*([a-z]+)\b(.*)$", line)
        if directive is None:
            if active:
                yield line
            continue

        command, argument = directive.groups()
        argument = argument.strip()
        if command in ("if", "ifdef", "ifndef"):
            if command == "if":
                selected = wkn51_condition(argument, macros)
            else:
                if not re.fullmatch(PP_IDENTIFIER, argument):
                    raise ValueError(f"Invalid WKN51 directive: {line.strip()}")
                selected = (argument in macros) == (command == "ifdef")
            stack.append((active, selected, False))
            active = active and selected
        elif command in ("elif", "else", "endif"):
            if not stack or (command != "elif" and argument):
                raise ValueError(f"Invalid WKN51 directive: {line.strip()}")
            parent, taken, saw_else = stack.pop()
            if command == "endif":
                active = parent
            else:
                if saw_else:
                    raise ValueError(f"Unexpected WKN51 directive after #else: {line.strip()}")
                selected = command == "else" or wkn51_condition(argument, macros)
                active = parent and not taken and selected
                stack.append((parent, taken or selected, command == "else"))
        elif active and command == "define":
            definition = re.fullmatch(rf"({PP_IDENTIFIER})(.*)", argument)
            if definition is None:
                raise ValueError(f"Invalid WKN51 directive: {line.strip()}")
            name, replacement = definition.groups()
            # A function-like definition still counts for defined(NAME).
            macros[name] = None if replacement.startswith("(") else replacement.strip()
        elif active and command == "undef":
            if not re.fullmatch(PP_IDENTIFIER, argument):
                raise ValueError(f"Invalid WKN51 directive: {line.strip()}")
            macros.pop(argument, None)
    if stack:
        raise ValueError("Unclosed WKN51 conditional")


def wkn51_table_names(source, table):
    source = re.sub(r"\\\r?\n", "", source)
    source = re.sub(r"""/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'""",
                    lambda match: " " if match[0].startswith("/") else match[0],
                    source, flags=re.S)
    source = "\n".join(wkn51_routed_lines(source))
    body = re.search(rf"\b{table}\s*\[\s*\]\s*=\s*\{{(.*?)\}}\s*;", source, re.S)
    if body is None:
        raise ValueError(f"Missing {table}")
    return set(re.findall(r'\bE\s*\(\s*"([^"]+)"\s*,', body[1]))


def build():
    names = {}
    covered = {}
    inputs = {BINDINGS, XP, ADOPT, WDM600, WKW120_LIST, WDM600_TABLE, WDM600_SUPPLEMENT, WKN6_USBD, HOST, CNG_DEF, *DEFS}

    def put(profiles, mod, name, code, priority):
        columns = names.setdefault((mod, name), {})
        for profile in profiles:
            covered[mod] = covered.get(mod, 0) | 1 << PROFILES.index(profile)
            if priority > columns.get(profile, (-1, ""))[0]:
                columns[profile] = priority, code

    old = PROFILES[:4]
    pre98 = PROFILES[:6]
    fe_supplements = {"ndis50": "ndis.sys", "ntoskrnl-ndis50": "ntoskrnl.exe",
                      "hal-ndis50": "hal.dll"}
    for path in sorted((ROOT / SYSTEMS).glob("*/*.exp")):
        inputs.add(path.relative_to(ROOT))
        profile = {"w98fe": "w98", "w98se": "w98se", "me": "me",
                   "w2k-sp4": "w2k", "xp-x86": "xp"}.get(path.parent.name)
        if profile is None:
            continue
        # XP SP3's kernel and HAL come from the surface below; its own NDIS.SYS
        # and USBD.SYS tables, which the import allow lists use, from here.
        if profile == "xp" and path.stem not in ("ndis", "usbd"):
            continue
        stem = path.stem
        supplement = profile == "w98" and stem in fe_supplements
        mod = fe_supplements[stem] if supplement else {
            "ntoskrnl": "ntoskrnl.exe", "hal": "hal.dll", "ntkern": "ntkern.vxd"
        }.get(stem, stem + ".sys")
        for name in path.read_text(encoding="ascii").split():
            put((profile,), mod, name, "S" if supplement else "N", 35 if supplement else 40)

    for row in rows(XP):
        mod = {"hal.lib": "hal.dll", "ntoskrnl.lib": "ntoskrnl.exe"}[row["library"]]
        for profile, column in zip(old, PROFILE_NAMES):
            code = {"system": "N", "exact": "W"}.get(row[column], "M")
            put((profile,), mod, row["name"], code, 30 if code != "M" else 0)
        put(("xp",), mod, row["name"], "N", 30)

    # _chkstk: XP has none, but route A serves it on NT 3.1 to 4.0 (record 0122,
    # section 5.1), so the surface rows above do not name it.
    inputs.add(HKERNEL)
    put(old, "ntoskrnl.exe", "_chkstk", "W", 30)

    wdm600 = sorted(name for name in read(WDM600).splitlines()
                    if name and not name.startswith("#"))
    for name in wdm600:
        put(PROFILES[6:9], "ntoskrnl.exe", name, "V", 20)
    # WINWDM.386 binds Wk600Exports on 95 with the option, its 9x-only block
    # included. Record 0083 sections 10 and 11 give their names a 95 cell
    # (earlier 6.00 names keep theirs); a name must be in the table to get one.
    # Phase 1 also adds two names to 95's own stage-2 tables.
    table600 = read(WDM600_TABLE).split("Wk600Exports[] = {", 1)[1].split("{ 0, 0 }", 1)[0]
    vmm_table = set(re.findall(r'\{ "([^"]+)", (?:\(PVOID\)|&\w+)', table600))
    for name in wkw120list.SECTION10_600 + wkw120list.SECTION11_600:
        if name not in vmm_table:
            raise ValueError("record 0083 name missing from Wk600Exports: " + name)
        put(PROFILES[4:6], "ntoskrnl.exe", name, "V", 20)
    for name in ("IoUnregisterPlugPlayNotificationEx", "ObDereferenceObjectDeferDelete"):
        put(PROFILES[4:6], "ntoskrnl.exe", name, "V", 20)
    # The table WKN6.SYS binds itself (rule I9): Wk600Exports and the NT
    # backend's supplement, not the WKW120.SYS tier list above. The block
    # gated to the 9x builds is not in WKN6.SYS.
    table600 = re.sub(r"^#if defined\(WK_VMM\).*?^#endif\n", "", table600,
                      flags=re.MULTILINE | re.DOTALL)
    supplement = read(WDM600_SUPPLEMENT).split("Wk600NtLookupSupplement(const char *name)", 1)[1]
    supplement = supplement.split("{ NULL, NULL }", 1)[0]
    wkn6_table = set(re.findall(r'\{ "([^"]+)", \(PVOID\)', table600))
    wkn6_table |= set(re.findall(r'\{ "([^"]+)", &\w+', table600))
    wkn6_table |= set(re.findall(r'\{ "([^"]+)", \(PVOID\)', supplement))
    if not wkn6_table:
        raise ValueError("WDM 6.00 table not found")
    if wkn6_table & set(wkw120list.NINEX_ONLY_600):
        raise ValueError("a 9x-only WDM 6.00 name is outside the table's 9x block")
    # The Windows 7 usbd.sys names WKN6.SYS answers itself (WkN6UsbdOwn).
    usbd_own = read(WKN6_USBD).split("PVOID WkN6UsbdOwn(const char *name)\n{", 1)[1]
    usbd_own = usbd_own.split("own[] = {", 1)[1].split("};", 1)[0]
    wkn6_usbd = re.findall(r'\{ "([^"]+)", \(PVOID\)', usbd_own)
    if not wkn6_usbd:
        raise ValueError("WkN6UsbdOwn table not found")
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
    for name in host_names:
        if name == "ExSetResourceOwnerPointerEx":
            # NT 3.50 and 3.51 own their resources but have no native setter.
            put(("nt31", "nt4"), "ntoskrnl.exe", name, "V", 20)
        elif name in default_names:
            put(old, "ntoskrnl.exe", name, "W", 25)
        else:
            put(old, "ntoskrnl.exe", name, "V", 20)

    for path, mod, profiles, code, priority in zip(
            DEFS, ("ndis.sys", "ndis.sys", "usbd.sys", "ks.sys",
                   "portcls.sys", "portcls.sys", "stream.sys"),
            (pre98, pre98, pre98, pre98, old, pre98[4:], pre98),
            ("D", "X", "K", "K", "K", "K", "K"), (22, 21, 20, 20, 20, 20, 20)):
        for name in defines(path):
            put(profiles, mod, name, code, priority)
    # Route A Setup installs these exports as RDCCNG.SYS. The INF and
    # miniport still refer to the import module cng.sys.
    for name in defines(CNG_DEF):
        if name.startswith("BCrypt"):
            put(pre98, "cng.sys", name, "G", 20)
    for row in rows(ADOPT):
        if row["WKNDIS.SYS"] == "supplied":
            put(("w98se", "me", "w2k"), row["Module"].lower(), row["Name"], "A", 20)

    for row in rows(BINDINGS):
        if row["surface"] == "466":
            put(("xp",), row["module"].lower(), row["name"], "N", 50)
        if row["profile"] in PROFILE_NAMES:
            profile = PROFILES[PROFILE_NAMES.index(row["profile"])]
            code = {"native-verified": "N", "exact": "W", "default-retained": "W",
                    "option-only": "O", "held": "M", "conditional": "C"}[row["classification"]]
            put((profile,), row["module"].lower(), row["name"], code, 50)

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

    # Fill gaps in cataloged kernel imports from the 95 stage-2 tables.
    # The measured bindings retain priority over a source-table entry.
    kernel = "ntoskrnl.exe"
    for path, table in W95_EXPORTS:
        inputs.add(path)
        body = read(path).split(f"const WK_EXPORT {table}[] = {{", 1)[1].split("};", 1)[0]
        for name in re.findall(r'\{ "([^"]+)",', body):
            if (kernel, name) in names:
                put(PROFILES[4:6], kernel, name, "W", 10)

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

    # The NDIS 5.1 stubs' own names (record 0044, section 3.2.1), for an
    # image the stubs load: the kernel table where the system lacks a name
    # (it is bound after the system's own), and the routed supplement's
    # names marked for Me, which only 98 SE lacks. They fill only a missing
    # or held cell: a name the system or the WDM supplement gives keeps it.
    # The names marked se are the ones 98 SE has and Me lacks.
    inputs.add(WKN51)
    stub = read(WKN51)
    supplement = "".join(stub.split(table + "[] = {", 1)[1].split("};", 1)[0]
                         for table in ("Wk51Supplement", "Wk51SeSupplement"))
    for profiles, mod, found in (
            (("w98se", "me", "w2k"), "ntoskrnl.exe", re.findall(r'\bK\("([^"]+)"', stub)),
            (("w98se", "me"), "ntoskrnl.exe", re.findall(r'\bR\("([^"]+)"', stub)),
            (("w98se", "me"), "hal.dll", re.findall(r'\bH\("([^"]+)"', stub)),
            (("w98se",), "ndis.sys", re.findall(r'/\*\s*me\s*\*/\s*E\("([^"]+)"', supplement)),
            # The FDDI filter library, which only Me lacks (record 0044, 3.3.4).
            (("me",), "ndis.sys", re.findall(r'/\*\s*se\s*\*/\s*E\("([^"]+)"', supplement))):
        for name in found:
            cells = names.get((mod, name), {})
            put(tuple(p for p in profiles if cells.get(p, (0, "-"))[1] in "-M"), mod, name, "A", 55)

    # The 98 SE stub resolves ndis.sys imports through Wk51Overrides even
    # if system NDIS lacks the export. WKN50F.SYS uses its own export list.
    for name in wkn51_table_names(stub, "Wk51Overrides"):
        cells = names.get(("ndis.sys", name), {})
        put(tuple(p for p in ("w98se",) if cells.get(p, (0, "-"))[1] in ("-", "M")),
            "ndis.sys", name, "A", 55)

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
    yield " * Options: O approximate WDM 1.20, V WDM 6.00, C conditional,"
    yield " * D NDIS, X NDIS 6, A NDIS 5.1 adopt, S 98 FE stub, K class module,"
    yield " * G RDCCNG.SYS (Route A NDIS 6.20)."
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
    yield "/* The ntoskrnl.exe names of WKN6.SYS's WDM 6.00 table (kernel/wdm600.c"
    yield " * Wk600Exports and w120/wk600nt.c's supplement), which it binds on 2000,"
    yield " * XP and Server 2003 (/WKN6, rule I9). */"
    yield "static const char *const InfWdm600Names[] = {"
    for name in sorted(wkn6_table, key=lambda n: n.encode("ascii")):
        yield f'    "{name}",'
    yield "};"
    yield "/* The usbd.sys names WKN6.SYS answers itself beside the system's"
    yield " * USBD.SYS (ndis/wkn6usbd.c WkN6UsbdOwn, rule I9). */"
    yield "static const char *const InfWkn6UsbdNames[] = {"
    for name in wkn6_usbd:
        yield f'    "{name}",'
    yield "    NULL"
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
