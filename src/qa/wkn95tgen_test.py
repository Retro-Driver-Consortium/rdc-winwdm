"""Check the Windows 95 stub's generated NDIS table (design record 0151).

Pass selftest to check without a library, or pass the Windows 2000 DDK
ndis.lib to check the full generated file too.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("wkn95tgen", ROOT / "src/ndis/wkn95tgen.py")
gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gen)


def check_supplement(definition, source):
    exports = [line.split(";", 1)[0].strip() for line in definition.splitlines()]
    exports = [line for line in exports if line]
    assert exports.pop(0) == "EXPORTS", "missing supplement export list"
    exports = [re.fullmatch(r"(\w+)(?:@\d+)?", line) for line in exports]
    assert all(exports), "malformed supplement export"

    table = source.split("static const WKPB_ENTRY supplement[] = {", 1)[1].split("};", 1)[0]
    rows = [re.fullmatch(r'\{\s*"([A-Za-z_]\w*)"\s*,[^{}]+\}', line.strip().rstrip(","))
            for line in table.splitlines() if line.strip()]
    assert all(rows), "malformed supplement row"
    assert sorted(row[1] for row in rows) == sorted(export[1] for export in exports), (
        "stub exports differ from supplement rows"
    )


def main():
    args = sys.argv[1:]
    if args == ["selftest"]:
        args = []
    if len(args) > 1:
        raise SystemExit(__doc__)
    generated = (gen.HERE / "wkn95tsys.c").read_bytes()
    source = generated.decode("ascii").replace("\r\n", "\n")
    table = source.split("#define W95T_IMPORTS(X)", 1)[1].split("\n\n", 1)[0]
    entries = [re.fullmatch(r"    X\((\w+)\)(?: \\)?", line)
               for line in table.splitlines()[1:]]
    assert all(entries), "malformed resolver row"
    names = [match[1] for match in entries]
    assert names == sorted(set(names)), "resolver names must be unique and sorted"
    assert gen.SUPPLEMENT not in source, "supplement must not be imported"
    catalog = set(gen.catalog_names())
    assert set(names) <= catalog, "resolver contains non-catalog names"
    declared = re.findall(r"^__declspec\(dllimport\) void __\w+ (\w+)\(", source, re.M)
    assert declared == names, "resolver rows differ from import declarations"
    omitted = source.split("/* Catalog names without an import declaration in this library:\n", 1)[1]
    omitted = omitted.split("\n */", 1)[0].splitlines()
    assert omitted == [" * " + name for name in sorted(catalog - set(names))]

    allow = (ROOT / "scripts/imports/rdcn95.sys.allow").read_text(encoding="ascii").splitlines()
    assert [line for line in allow if line and not line.startswith("#")] == [
        "ndis.sys!" + name for name in names
    ], "allowlist differs from resolver"
    check_supplement((gen.HERE / "wkn95t.def").read_text(encoding="ascii"),
                     (gen.HERE / "wkn95t.c").read_text(encoding="ascii"))
    if args:
        assert generated == gen.generate(args[0]), "table differs from the DDK import library"
    print("wkn95tgen: %d native imports, %d catalog-only names" % (len(names), len(omitted)))


if __name__ == "__main__":
    main()
