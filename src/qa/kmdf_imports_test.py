"""Check a built WDF01000.SYS against its link-time import contract.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
from pathlib import Path
import re
import runpy

SRC = Path(__file__).resolve().parents[1]
REQUIRED_MODULES = {"ntoskrnl.exe", "wdfldr.sys"}
LOADER_EXPORTS = {"WdfRegisterLibrary", "WdfLdrDiagnosticsValueByNameAsULONG"}
OPTIONAL = {
    "ExAllocateTimer", "ExSetTimer", "ExCancelTimer", "ExDeleteTimer",
    "PoGetSystemWake", "PoSetSystemWake", "IoGetDevicePropertyData",
    "IoSetDevicePropertyData", "IoCreateDeviceSecure", "KeSetCoalescableTimer",
    "KdRefreshDebuggerNotPresent", "KeGetCurrentProcessorIndex",
}


def check_loader_def(parser):
    """The framework links its wdfldr.sys imports from build_kmdf.py's names
    and stdcall argument sizes; the own loader (src/kmdf/ldr, lane kmdfldr)
    must export each under the same name with the same size, or a bound
    framework would unbalance the stack. Checked once both are in the tree."""
    deffile = SRC / "kmdf/ldr/wdfldr.def"
    if not deffile.exists():
        print("wdfldr.def: not in this tree; loader export check skipped")
        return
    pinned = dict(runpy.run_path(str(SRC / "installer/build_kmdf.py"),
                                 run_name="kmdf_imports_test")["WDFLDR_EXPORTS"])
    exported = {}
    for line in deffile.read_text(encoding="ascii").splitlines():
        m = re.match(r"\s*(\w+)\s*=\s*_?(\w+)@(\d+)\s*$", line)
        if m:
            exported[m.group(1)] = (m.group(2), int(m.group(3)))
    # The client's decorated imports are pinned by the NDIS KMDF stub build.
    client_build = (SRC / "installer/build_msvc.py").read_text(encoding="ascii")
    client_defs = re.search(r"self\.import_lib\('ndis/wdfldr'.*?\[(.*?)\]",
                            client_build, re.DOTALL)
    if not client_defs:
        parser.exit(1, "Cannot find the embedded KMDF client's import names.\n")
    client = {name: int(size) for name, size in
              re.findall(r"'(\w+)@(\d+)'", client_defs.group(1))}
    if not client:
        parser.exit(1, "The embedded KMDF client has no decorated imports.\n")
    # Each argument in these declarations is a pointer. Count 32-bit slots
    # independently of the host pointer size.
    header = (SRC / "kmdf/ldr/wdfldr.h").read_text(encoding="ascii")
    expected = {**pinned, **client, "DllInitialize": 4}
    for name, size in expected.items():
        declaration = re.search(r"\bNTAPI\s+" + name + r"\s*\(([^)]*)\);", header)
        if not declaration:
            parser.exit(1, "No NTAPI declaration for %s.\n" % name)
        params = declaration.group(1).split(",")
        if any(not re.fullmatch(r"\s*P\w+\s+\**\w+\s*", p) for p in params):
            parser.exit(1, "Unexpected x86 ABI parameter for %s.\n" % name)
        if 4 * len(params) != size:
            parser.exit(1, "Declared x86 argument bytes for %s do not match %d.\n" % (name, size))
        if exported.get(name) != (name, size):
            parser.exit(1, "wdfldr.def does not export %s with %d argument bytes: %r\n"
                        % (name, size, exported.get(name)))
    print("wdfldr.def: %d framework, client and host entry points match their x86 ABI" % len(expected))


def check_x86_list(parser, pe, path):
    """The image is held to scripts/imports/wdf01000.sys.allow row for row,
    and, once the catalogs its systems line names are in the tree (they come
    with the WDM 6.00 supply for 2000 to Vista), by check-imports.py itself."""
    lists = SRC.parent / "scripts/imports"
    listing = (lists / "wdf01000.sys.allow").read_bytes().decode("ascii")
    faults = pe["compare"](pe["imports"](path.read_bytes()), pe["parse_list"](listing))
    if faults:
        parser.exit(1, "wdf01000.sys.allow: " + "; ".join(faults) + "\n")
    systems = pe["list_systems"](listing)
    missing = [s for s in systems if not (lists / "systems" / s).is_dir()]
    if not missing:
        if pe["main"]([str(path)]):
            parser.exit(1, "check-imports.py fails WDF01000.SYS against wdf01000.sys.allow\n")
        return
    present = [s for s in systems if s not in missing]
    data = path.read_bytes()
    declared = set()
    pe["parse_list"](listing, declared)
    try:
        # The DATA rows need no catalog: their IAT slots and the absence of
        # branches through them are checked from the image alone.
        pe["check_data_imports"](data, pe["imports"](data), declared, systems,
                                 "wdf01000.sys.allow")
        pe["check_systems"](pe["parse_list"](listing), present, pe["disk_catalog"](str(lists)),
                            pe["list_own"](listing), pe["list_hosted"](listing),
                            pe["disk_routes"](str(lists)))
    except pe["Fault"] as error:
        parser.exit(1, "wdf01000.sys.allow: %s\n" % error)
    print("wdf01000.sys.allow: rows match; %d DATA rows bound by IAT slot; held to %s;"
          " catalogs of %s not in this tree"
          % (len(declared), ", ".join(present) or "no system", ", ".join(missing)))


def check_amd64_list(pe, data, listing, catalog):
    imported = pe["imports"](data)
    declared = set()
    rows = pe["parse_list"](listing, declared)
    faults = pe["compare"](imported, rows)
    if faults:
        raise pe["Fault"]("; ".join(faults))
    systems = pe["list_systems"](listing)
    pe["check_data_imports"](data, imported, declared, systems, "wdf01000.sys.amd64.allow")
    pe["check_systems"](rows, systems, catalog, pe["list_own"](listing))
    return systems


def self_test(pe):
    # The fixture uses real 8-byte import thunks. The own loader exports do
    # not need a system catalog entry; a kernel gap must be reported.
    data = pe["make_pe"]({"ntoskrnl.exe": ["DbgPrint"],
                          "wdfldr.sys": sorted(LOADER_EXPORTS)}, machine=0x8664)
    listing = ("# systems: xp-x64 w2k3-x64 vista-x64\n# own: wdfldr.sys\n"
               "ntoskrnl.exe!DbgPrint\n" +
               "".join("wdfldr.sys!" + name + "\n" for name in sorted(LOADER_EXPORTS)))

    def catalog(system, filename):
        assert filename == "ntoskrnl.exp"
        return {"DbgPrint"}

    assert check_amd64_list(pe, data, listing, catalog) == ["xp-x64", "w2k3-x64", "vista-x64"]
    for xp_catalog, diagnostic in ((None, "xp-x64 has no catalog for ntoskrnl.exe"),
                                   (set(), "xp-x64 lacks ntoskrnl.exe!DbgPrint")):
        try:
            check_amd64_list(pe, data, listing,
                             lambda system, filename: xp_catalog if system == "xp-x64"
                             else catalog(system, filename))
        except pe["Fault"] as error:
            assert str(error) == diagnostic
        else:
            raise AssertionError("an amd64 catalog gap passed: " + diagnostic)
    for altered in (listing.replace("DbgPrint", "ZwClose"),
                    listing + "ntoskrnl.exe!ZwClose\n"):
        try:
            check_amd64_list(pe, data, altered, catalog)
        except pe["Fault"]:
            continue
        raise AssertionError("an amd64 import list with different rows passed")
    print("kmdf_imports_test: PE32+ allow-list and catalog cases passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("image", nargs="?")
    parser.add_argument("--loader-def", action="store_true",
                        help="check the loader's x86 export declarations without a PE image")
    args = parser.parse_args()
    if args.loader_def:
        check_loader_def(parser)
        return
    pe = runpy.run_path(str(SRC.parent / "scripts/check-imports.py"))
    if args.image == "selftest":
        self_test(pe)
        path = SRC / "build/kmdf/amd64/WDF01000.SYS"
        if not path.is_file():
            return
    else:
        path = Path(args.image) if args.image else SRC / "build/kmdf/x86/WDF01000.SYS"
    data = path.read_bytes()
    image = pe["Image"](data)
    imports = {}
    for (module, name), _ in image.import_slots():
        imports.setdefault(module.lower(), set()).add(name)

    if pe["u16"](image.data, image.opt + 68) != 1:
        parser.exit(1, "WDF01000.SYS must use the native subsystem.\n")
    modules = set(imports)
    allowed_modules = REQUIRED_MODULES | {"hal.dll"}
    if not REQUIRED_MODULES <= modules <= allowed_modules or (not image.wide and modules != allowed_modules):
        parser.exit(1, "Unexpected import modules: " + ", ".join(sorted(imports)) + "\n")
    if imports["wdfldr.sys"] != LOADER_EXPORTS:
        parser.exit(1, "The loader imports must be the two undecorated KMDF exports.\n")
    for module, names in imports.items():
        forbidden = {name for name in names if name is None or name in OPTIONAL or
                     name.startswith(("#", "PoFx", "USBD_", "Wdmlib", "AuxKlib"))}
        if forbidden:
            parser.exit(1, "Unexpected imports from " + module + ": " +
                        ", ".join(sorted(map(str, forbidden))) + "\n")
        print(f"{module}: {len(names)} named imports")
    check_loader_def(parser)
    if image.wide:
        lists = SRC.parent / "scripts/imports"
        listing = (lists / "wdf01000.sys.amd64.allow").read_text(encoding="ascii")
        try:
            systems = check_amd64_list(pe, data, listing, pe["disk_catalog"](str(lists)))
        except pe["Fault"] as error:
            parser.exit(1, "wdf01000.sys.amd64.allow: %s\n" % error)
        for system in systems:
            print(system + ": all system imports listed in its catalog")
    else:
        check_x86_list(parser, pe, path)


if __name__ == "__main__":
    main()
