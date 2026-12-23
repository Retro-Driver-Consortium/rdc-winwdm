# Hold the names the host takes from the devices' filter lists (hmain.c, record 0190).
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]


def main():
    source = (SRC / "host/hmain.c").read_text(encoding="ascii")
    code = source[source.index("static PWCHAR holdFilters;"):source.index("/* While the host holds drivers back (hhold.h): whether")].rstrip()
    begin = re.search(r"^static void holdBegin\(.*?^\}", source, re.M | re.S)[0]
    walks = re.findall(r'WhOpenKey\(&key, root, (L"\w+"), FALSE\)\)\) \{ (filterNames\(key, \d, \w+\);) ZwClose\(key\); \}', begin)
    assert [w[0] for w in walks] == ['L"Devices"', 'L"Drivers"'], begin
    assert "if (holdFilters && holdFilters[WhHoldFind(" in re.search(r"^static BOOLEAN holdEarly\(.*?^\}", source, re.M | re.S)[0]
    code += "\nstatic void walk(HANDLE root)\n{\n    HANDLE key;\n    holdFilters = names;\n" + "".join(
        "    if (NT_SUCCESS(WhOpenKey(&key, root, %s, FALSE))) { %s ZwClose(key); }\n" % w for w in walks) + "}\n"
    bus = (SRC / "host/hbus.c").read_text(encoding="ascii")
    held = re.search(r"^WH_DRIVER \*WhHeldDrivers\(void\) \{[^\n]*\}$", source, re.M)[0]
    code += "\n" + held + "\n" + re.search(r"^BOOLEAN WhHeldFor\(PCWSTR ids\)\n\{.*?^\}", source, re.M | re.S)[0] + "\n" + re.search(
        r"^static BOOLEAN reservedNode\([^\n]*\}$", bus, re.M)[0] + "\n" + "\n".join(
        re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)\n\{.*?^\}", bus, re.M | re.S)[0]
        for name in ("multiHas", "WhDriverIsFunction", "WhDriverByService", "functionFor", "firstId", "readFilters",
                     "buildStack", "applyFilterInfs", "WhNodeChooseDrivers")) + "\n"
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as path:
        path = Path(path)
        exe = path / ("hhold_filters_test.exe" if os.name == "nt" else "hhold_filters_test")

        def run(text):
            (path / "hhold_filters_under_test.h").write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-fshort-wchar", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(path),
                                 "-I", str(SRC / "host"), str(SRC / "qa/hhold_filters_test.c"), str(SRC / "host/htree.c"),
                                 "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        assert result.returncode == 0, result.stdout or result.stderr
        print(result.stdout, end="")
        altered = (
            ("lower filters left out", 'L"UpperFilters", L"LowerFilters"', 'L"UpperFilters", L"UpperFilters"'),
            ("a REG_SZ left out", "(type != REG_MULTI_SZ && type != REG_SZ)", "(type != REG_MULTI_SZ)"),
            ("the INFs' settings not reached", "filterNames(key, 5, TRUE)", "filterNames(key, 3, TRUE)"),
            ("the devices' settings not reached", "filterNames(key, 2, FALSE)", "filterNames(key, 1, FALSE)"),
            ("a device's own key not read", "i < 2 && depth <= 1;", "i < 2 && depth <= (inf ? 1u : 0u);"),
            ("any key looked into", "(depth == 1 || (inf && depth == 2)) && !filterKey", "depth == 1 && !filterKey"),
            ("values of an INF's own key taken", "i < 2 && depth <= 1;", "i < 2 && depth <= 2;"),
            ("below a part not looked", "filterNames(key, 5, TRUE)", "filterNames(key, 4, TRUE)"),
            ("a list longer than the stack takes", "bytes = FILTERS;", "bytes = ROOM;"),
            ("a long name ends the walk", "if (status == STATUS_BUFFER_OVERFLOW) continue;", ""),
            ("a key left open", "        ZwClose(child);\n", ""),
            ("a waiting driver's INF not applied", "applyFilterInfs(n, WhHeldDrivers(), TRUE);", "applyFilterInfs(n, NULL, TRUE);"),
            ("settings given to a device that waits itself", "&& reservedNode(n)) {", "&& reservedNode(n) && 0) {"),
            ("a waiting driver taken for unready", "(!held && !d->Ready)", "((!held || held) && !d->Ready)"),
            ("the wait's drivers asked after it", "reserving ? heldDrivers : NULL", "heldDrivers"),
            ("no word about a subtree left out", "        WhLog(\"host: no memory for the filters' names below", "        if (0) WhLog(\"host: no memory for the filters' names below"),
            ("a buffer left", "    WhFree(buffer);\n}", "    if (depth) WhFree(buffer);\n}"),
        )
        for name, old, new in altered:
            at = code.rindex(old)
            result = run(code[:at] + new + code[at + len(old):])
            assert result.returncode == 1 and "line " in result.stdout, (name, result.stdout)
        print("hhold_filters_test: %d altered copies rejected" % len(altered))


if __name__ == "__main__":
    main()
