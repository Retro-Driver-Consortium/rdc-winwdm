# Planted faults in the boot publisher's promotion (record 0101, amendment
# for NT 3.1 to 3.51, "The route WKWDFX writes" and "HOSTCTL"): each altered
# copy of kmdf/wkwdfboot.c must make qa/wkwdfboot_test.c fail.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


SRC = Path(__file__).resolve().parents[1]

ALTERATIONS = (
    # A promotion that keeps WKWDFX's RouteSetBy.
    ("keeps-route-set-by", '        status = ZwDeleteValueKey(root, &pendingName);\n'
     '        if (status == STATUS_OBJECT_NAME_NOT_FOUND) status = STATUS_SUCCESS;',
     '        status = STATUS_SUCCESS;'),
    # The mark dropped but not flushed before the route changes.
    ("route-set-by-unflushed", '        if (NT_SUCCESS(status)) {\n            *step = L"FlushRouteSetBy";\n'
     '            status = ZwFlushKey(root);\n        }\n',
     ''),
    # A promotion that reads the old own build first.
    ("reads-replaced-build", "    if (capture.Route == WK_WDF_OWN) {\n        *step = L\"ReadActiveBuild\";",
     "    if (capture.Route == WK_WDF_OWN || promote) {\n        *step = L\"ReadActiveBuild\";"),
)


def main():
    cc = shlex.split(os.environ.get("CC", "cc"))
    source = (SRC / "kmdf/wkwdfboot.c").read_text(encoding="ascii")
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as folder:
        path = Path(folder)
        for case, original, altered in ALTERATIONS:
            if source.count(original) != 1:
                raise ValueError("expected one alteration site for " + case)
            copy = path / "wkwdfboot.c"
            copy.write_text(source.replace(original, altered, 1), encoding="ascii")
            binary = path / "wkwdfboot_test"
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-fshort-wchar",
                                 "-Iqa/wkwdfboot_host", "-I", str(SRC / "kmdf"), "-DWK_WDF_PUBLISH_BOOT", "-DWK_WDF_HOST_ROUTE",
                                 "qa/wkwdfboot_test.c", "kmdf/wkwdfbootsys.c", str(copy),
                                 "kmdf/wkwdfclient.c", "-o", str(binary)],
                           cwd=SRC, check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            if result.returncode == 0:
                raise ValueError("altered copy survived " + case)
        print(f"wkwdfboot_alter: {len(ALTERATIONS)} altered promotions caught")


if __name__ == "__main__":
    main()
