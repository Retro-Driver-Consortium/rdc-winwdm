"""Compare HOSTCTL's PE writer and resolver name sets with wkn51probe.py.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))
from wkn51probe import (MAX_CARRIED_SIZE, cng_names, companion, ndis6_hal_local, ndis6_names,  # noqa: E402
                        required_imports_ndis6)


def check_tables(layer, forward, local, hal):
    source = (SRC / "qa" / "hostctl_ndis6_names.h").read_text(encoding="ascii")
    for label, names in zip(("Layer", "Forward", "Local", "LocalHal"), (layer, forward, local, hal)):
        table = re.search(r"hcN6" + label + r"\[\] = \{(.*?)\};", source, re.S)
        assert table and table[1].strip().endswith("NULL"), label
        entries = re.findall(r'"([^"]+)"', table[1])
        assert len(entries) == len(names) and set(entries) == names, label


def check_cng(cng):
    """HOSTCTL's cng.sys list is wkn51probe.py's (kernel/wkcngtab.c)."""
    source = (SRC / "qa" / "hostctl_ndis6_probe.h").read_text(encoding="ascii")
    table = re.search(r"hcN6Cng\s*\[\]\s*=\s*\{(.*?)\};", source, re.S)
    assert table, "Cng"
    entries = re.findall(r'"([^"]+)"', table[1])
    assert len(entries) == len(cng) and set(entries) == cng, "Cng"


def parity(tool, reference, driver):
    target = reference.parent / "hostctl.sys"
    subprocess.run([sys.executable, "-B", INSTALLER / "wkn51probe.py",
                    "--ndis6", driver, reference], check=True, capture_output=True)
    subprocess.run([tool, "--ndis6-probe", driver, target], check=True)
    assert target.read_bytes() == (reference / (driver.name + ".W51.SYS")).read_bytes(), driver.name


def refuse(tool, reference, driver, reason):
    target = reference.parent / "refused.sys"
    for command in ([sys.executable, "-B", INSTALLER / "wkn51probe.py", "--ndis6", driver, reference],
                    [tool, "--ndis6-probe", driver, target]):
        result = subprocess.run(command, capture_output=True, text=True, check=False)
        assert result.returncode != 0 and reason in result.stderr, result
    assert not target.exists() and not (reference / (driver.name + ".W51.SYS")).exists()


def main(tool, vendor):
    layer, forward, local = ndis6_names()
    hal = ndis6_hal_local()
    check_tables(layer, forward, local, hal)
    cng = cng_names()
    check_cng(cng)
    start = {("ndis.sys", "NdisMRegisterMiniportDriver")}
    assert "NdisMQueryAdapterInstanceName" in layer
    start.add(("ndis.sys", "NdisMQueryAdapterInstanceName"))
    rows = ({("NDIS.SYS", name) for name in layer | forward} |
            {("NTOSKRNL.EXE", name) for name in local} |
            # The route's hal.dll forms leave the companion; KfRaiseIrql is kept.
            {("HAL.DLL", name) for name in hal} | {("hal.dll", "KfRaiseIrql")} |
            {("ndis.sys", "NdisMSleep"), ("HAL.DLL", "#37"),
             ("ntoskrnl.exe", "KeInitializeEvent"), ("usbd.sys", "USBD_ParseConfigurationDescriptorEx"),
             ("a", "KeA"), ("a.dll", "KeB")} |
            # The served cng.sys names leave the companion; another is kept.
            {("cng.sys", name) for name in cng if name != "BCryptHashData"} |
            {("CNG.SYS", "BCryptHashData"), ("CNG.SYS", "BCryptNotServed")})
    derived = {("ndis.sys", name) for name in (
        "NdisAllocateCloneNetBufferList", "NdisFreeCloneNetBufferList",
        "NdisAllocateFragmentNetBufferList", "NdisFreeFragmentNetBufferList",
        "NdisAllocateReassembledNetBufferList", "NdisFreeReassembledNetBufferList",
        "NdisBuildScatterGatherList", "NdisFreeScatterGatherList", "NdisMConfigMSIXTableEntry",
    )}
    fixture_data = companion(start | derived, "derived.sys")
    assert not required_imports_ndis6(fixture_data)
    with TemporaryDirectory(dir=SRC / "build") as directory:
        work = Path(directory)
        reference = work / "reference"
        reference.mkdir()
        fixture = work / "derived.sys"
        fixture.write_bytes(fixture_data)
        parity(tool, reference, fixture)
        fixture = work / "mixed.sys"
        fixture.write_bytes(companion(rows, fixture.name))
        parity(tool, reference, fixture)
        fixture = work / "boundary.sys"
        fixture.write_bytes(companion(start, fixture.name).ljust(MAX_CARRIED_SIZE, b"\xa5"))
        parity(tool, reference, fixture)

        locks = {("ndis.sys", name) for name in
                 ("NdisAcquireReadWriteLock", "NdisReleaseReadWriteLock")}
        for suffix in ("Acquire", "Release", ""):
            added = {("ndis.sys", "NdisDpr" + suffix + "ReadWriteLock")} if suffix else set()
            fixture = work / ("lock-" + suffix + ".sys")
            image = companion(start | added, fixture.name)
            fixture.write_bytes(image)
            parity(tool, reference, fixture)
            assert required_imports_ndis6(image) == (locks if suffix else set())

        for filename, imports, reason in (
            ("ordinal.sys", start | {("ndis.sys", "#12")}, "import NDIS functions by name"),
            ("unknown.sys", start | {("ndis.sys", "NdisUnknown")}, "outside the NDIS 6 layer"),
            ("ntmdl.sys", start | {("ndis.sys", "NdisQueryBufferSafe")}, "outside the NDIS 6 layer"),
            ("legacy.sys", {("ndis.sys", "NdisMSleep")}, "no NdisMRegisterMiniportDriver"),
        ):
            fixture = work / filename
            fixture.write_bytes(companion(imports, fixture.name))
            refuse(tool, reference, fixture, reason)
        fixture = work / "invalid.sys"
        fixture.write_bytes(b"MZ".ljust(64, b"\0"))
        refuse(tool, reference, fixture, "PE")
        fixture = work / "large.sys"
        fixture.write_bytes(companion(start, fixture.name).ljust(MAX_CARRIED_SIZE + 1, b"\0"))
        refuse(tool, reference, fixture, "exceeds 16 MiB")
        fixture = work / "delay.sys"
        delayed = bytearray(companion(start, fixture.name))
        struct.pack_into("<II", delayed, 0x58 + 96 + 13 * 8, 0x1000, 32)
        fixture.write_bytes(delayed)
        refuse(tool, reference, fixture, "cannot use delay imports")
        for driver in vendor:
            parity(tool, reference, driver)
    print("HOSTCTL NDIS 6 probe parity passed" +
          (" (including %s)" % ", ".join(v.name for v in vendor) if vendor else ""))


if __name__ == "__main__":
    args = sys.argv[1:]
    if args[:1] == ["selftest"]:
        args = args[1:]
    main(SRC / "build" / "hostctl_test", [Path(a).resolve() for a in args])
