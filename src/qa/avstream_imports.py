"""Check AVStream demand against the hosted NT surface (design record 0050).

    python3 -B qa/avstream_imports.py --exports <NT-image-root> --camera <usbvideo.sys>

Use the NT image layout of qa/host_resolve.py. With --usbd, check the image
that would win the host's file-first lookup. With no USBD image, check the
host's own USBD table. The check exits 1 while any import is unavailable.
Selftest uses the checked-in inventories and checks the built KS image when
present. The external images are read in place.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from collections import Counter
import csv
import re
import runpy
from pathlib import Path

import host_resolve
import wdm_level_surface
from check_nt_imports import exports, imports
from standin_names import def_exports, table


SRC = Path(__file__).resolve().parents[1]
INVENTORY = SRC.parent / "docs" / "testing" / "avstream-surface"
MAP = SRC / "kernel" / "ks_avstream_exports.inc"
MAP_ROW = re.compile(r"^WK_AVS_EXPORT\(\w+, ([1-6]), (\w+), (\d+),", re.M)
CAMERA_COUNTS = {"ks.sys": 35, "ntoskrnl.exe": 50, "hal.dll": 2, "usbd.sys": 3}


def load_demand():
    with (INVENTORY / "demand.csv").open(encoding="ascii", newline="") as f:
        rows = [(r["Image"], r["Module"], r["Name"]) for r in csv.DictReader(f)]
    if len(rows) != len(set(rows)):
        raise ValueError("duplicate demand.csv row")
    camera = {(module, name) for image, module, name in rows if image == "usbvideo.sys"}
    if Counter(module for module, _ in camera) != CAMERA_COUNTS:
        raise ValueError("usbvideo.sys must have the recorded 90 imports across four modules")
    with (INVENTORY / "ks-coverage.csv").open(encoding="ascii", newline="") as f:
        coverage = {r["Name"] for r in csv.DictReader(f) if r["Module"] == "ks.sys"}
    if coverage != {name for _, module, name in rows if module == "ks.sys"}:
        raise ValueError("KS coverage differs from the union of demand.csv")
    return camera, coverage


def load_surface(coverage):
    contents = MAP.read_text(encoding="ascii")
    rows = MAP_ROW.findall(contents)
    planned = {name: int(step) for step, name, _ in rows}
    if len(rows) != len(planned) or len(rows) != contents.count("\nWK_AVS_EXPORT("):
        raise ValueError("duplicate or malformed AVStream map row")
    if coverage != planned.keys():
        raise ValueError("AVStream map differs from coverage: " +
                         ", ".join(sorted(coverage ^ planned.keys())))
    text = (SRC / "host" / "hksusb.c").read_text(encoding="ascii")
    ks = table(text, "WhKsExports")
    legacy = def_exports((SRC / "kernel" / "ks.def").read_text(encoding="ascii"))
    implemented = {name for name, step in planned.items() if step == 2}
    deferred = {name: step for name, step in planned.items() if step != 2}
    if ks != legacy | {"KsCompletePendingRequest"} or "WK_AVS_HOST_2(name) { #name, (PVOID)name }," not in text:
        raise ValueError("host and standalone KS exports disagree with the AVStream map")
    return deferred, ks | implemented, table(text, "WhUsbdExports")


def check_ks_image(path, names):
    direct = {name for name, forward in exports(path).items() if not name.startswith("#") and forward is None}
    if direct != names:
        raise ValueError("KS.SYS export set differs from the map: " + ", ".join(sorted(direct ^ names)))


def check_camera(path, demand):
    # Check the mapped loader's regular imports and also rule out delay imports
    # outside that surface using the package import reader.
    normal = {(module, name) for module, names in imports(path, kit_image=False).items() for name in names}
    read = runpy.run_path(str(SRC.parent / "scripts" / "check-imports.py"))["imports"]
    if normal != demand or read(path.read_bytes()) != demand:
        raise ValueError("usbvideo.sys image imports differ from the recorded demand")


def unresolved(demand, deferred, ks, usbd, resolved):
    missing = {}
    for module, name in sorted(demand):
        symbol = f"{module}!{name}"
        if module == "ks.sys":
            if name in deferred:
                missing[symbol] = f"unavailable (AVStream step {deferred[name]})"
            elif name not in ks:
                missing[symbol] = "unresolved"
        elif module == "usbd.sys":
            if name not in usbd:
                missing[symbol] = "unresolved"
        elif not resolved[symbol]:
            missing[symbol] = "unresolved"
    return missing


def kernel_imports(camera):
    return {f"{module}!{name}" for module, name in camera if module in ("ntoskrnl.exe", "hal.dll")}


def selftest(camera, deferred, ks, usbd):
    # Model an available kernel/HAL set, then withdraw one name. Private
    # system images are optional for make check and required for a real read.
    resolved = dict.fromkeys(kernel_imports(camera), "system")
    missing = unresolved(camera, deferred, ks, usbd, resolved)
    assert missing.keys() == {f"ks.sys!{name}" for module, name in camera if module == "ks.sys" and name in deferred}
    assert len(missing) == 9 and "KsInitializeDriver" in ks
    assert missing["ks.sys!KsStreamPointerClone"] == "unavailable (AVStream step 3)"
    assert not unresolved(camera, {}, ks | deferred.keys(), usbd, resolved)
    resolved["hal.dll!KfReleaseSpinLock"] = None
    missing = unresolved(camera, deferred, ks, usbd - {"USBD_ParseDescriptors"}, resolved)
    assert {symbol for symbol, status in missing.items() if status == "unresolved"} == {
        "hal.dll!KfReleaseSpinLock", "usbd.sys!USBD_ParseDescriptors"
    }
    path = SRC / "build" / "KS.SYS"
    if path.is_file():
        check_ks_image(path, ks | deferred.keys())
        print("avstream_imports: KS.SYS exports the complete catalog with 19 step 3 stubs")
    path = SRC / "build" / "WIN95" / "KS.SYS"
    if path.is_file():
        check_ks_image(path, ks | {"DllInitialize"})
        vmm_imports = {name for names in imports(path, kit_image=False).values() for name in names}
        missing = vmm_imports - wdm_level_surface.vmm_names()
        if missing:
            raise ValueError("WINWDM.386 lacks Windows 95 KS imports: " + ", ".join(sorted(missing)))
        print(f"avstream_imports: Windows 95 KS.SYS exports implemented names and resolves {len(vmm_imports)} imports")
    print("avstream_imports selftest: 90 camera imports, 63 KS names, and refusal diagnostics passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("mode", nargs="?", choices=["selftest"])
    parser.add_argument("--exports", type=Path, help="root of the hosted NT kernel/HAL images")
    parser.add_argument("--camera", type=Path, help="XP x86 usbvideo.sys")
    parser.add_argument("--usbd", type=Path, help="USBD.SYS image selected by file-first lookup")
    args = parser.parse_args()
    if not args.mode and not (args.exports and args.camera):
        parser.error("supply --exports and --camera for a camera binding check")
    camera, coverage = load_demand()
    deferred, ks, usbd = load_surface(coverage)
    if args.mode == "selftest":
        selftest(camera, deferred, ks, usbd)
        return 0

    check_camera(args.camera, camera)
    if args.usbd:
        usbd = {name for name, forward in exports(args.usbd).items() if forward is None}
    where = host_resolve.resolve(str(args.exports), sorted(kernel_imports(camera)))
    failed = False
    for system, resolved in where.items():
        missing = unresolved(camera, deferred, ks, usbd, resolved)
        non_ks = [symbol for symbol in missing if not symbol.startswith("ks.sys!")]
        print(f"{system}: {len(camera) - len(missing)}/{len(camera)} imports resolved; "
              f"{len(non_ks)} unresolved non-KS imports")
        for symbol, reason in missing.items():
            print(f"  {symbol}: {reason}")
        failed |= bool(missing)
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
