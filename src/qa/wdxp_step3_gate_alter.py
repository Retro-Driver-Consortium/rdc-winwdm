"""Check the gate comparison and the existing runtime controls.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import tempfile
import sys

from wdxp_step1_alter import CC, FLAGS, SRC, check
from wdxp_step3_gate_manifest import (
    ADVANCE, CRITICAL, HAL_TABLE, HASH, binding_receipt, can_gate, check_modes, compare,
    gate_capabilities, loss_flags, matrix, projection, providers, recorded_imports,
)
from wdxp_step13_manifest import FE_CONDITION, step12


def projected_mode_cases():
    partial, held, native, exact, opted = (
        ("ntoskrnl.exe", name) for name in (
            "KeSetImportanceDpc", "KeAreApcsDisabled", "DbgBreakPointWithStatus",
            "RtlQueryRegistryValues", "RtlGetVersion",
        )
    )
    before = {partial: "legacy-partial", held: "held", native: "system",
              exact: "exact", opted: "opt-in-partial", HAL_TABLE: "legacy-partial"}
    after, moved = projection("NT fixture", before, {HAL_TABLE})
    assert moved == {partial} and after[HAL_TABLE] == before[HAL_TABLE]
    for pair, changed, expected in (
        (partial, "legacy-partial", "default"),
        (partial, "held", "opted"),
        (held, "opt-in-partial", "provider"),
        (native, "legacy-partial", "provider"),
        (HAL_TABLE, "opt-in-partial", "provider"),
        (exact, "held", "provider"),
        (opted, "held", "provider"),
    ):
        try:
            check_modes(before, after | {pair: changed}, moved)
        except AssertionError as exc:
            assert exc.args[0][:2] == (pair, expected)
        else:
            raise AssertionError((pair, changed, "alteration passed"))
    assert can_gate(loss_flags(True, True, True), coverage_complete=True)
    assert not can_gate(loss_flags(True, True, True), coverage_complete=False)
    assert not can_gate(loss_flags(True, False, False), coverage_complete=True)
    assert not can_gate(loss_flags(False, True, False), coverage_complete=True)


def current_vmm_modes(directory):
    flags = ["-m32", "-march=pentium", "-pthread", "-DWK_XP_CX8_HOST_TEST",
             "-I" + str(SRC / "qa/vmm_hio_host"), "-I" + str(SRC / "include")]
    helpers = ("kernel/vxd_lookup.c", "kernel/wdmcpu.c", "kernel/vxd_uuid.c", "kernel/wdmrtl.c", "kernel/wdmsd.c", "host/hmathc.c")
    args = ("vxd_approx.c", "vmm_approx_test.c")
    check(directory, "VMM option control", args[0], None, None, args[1], flags, helpers=helpers)
    check(directory, "partial bound by default", args[0], "optedIn ? WkApproximateExports : NULL",
          "((void)optedIn, WkApproximateExports)", args[1], flags, helpers=helpers,
          failure='WkApproximateLookup(FALSE, "ExSystemTimeToLocalTime") == NULL')
    check(directory, "opt-in export removed", args[0],
          '{ "ExSystemTimeToLocalTime", (PVOID)exSystemTimeToLocalTime },',
          '{ "KeWrongName", (PVOID)exSystemTimeToLocalTime },', args[1], flags, helpers=helpers,
          failure="toLocal && toSystem && feature")
    check(directory, "unbound name supplied", args[0], "    { NULL, NULL }",
          '    { "KeNone", (PVOID)exSystemTimeToLocalTime },\n    { NULL, NULL }',
          args[1], flags, helpers=helpers,
          failure='WkLoaderLookupTables(tables, TRUE, "KeNone") == NULL')


def landed_cases():
    audit, baseline, _ = providers()
    previous, _, _ = matrix(audit.keys())
    imports = recorded_imports()
    effects, candidates, summaries = compare(
        imports, audit, baseline, previous | {HASH: gate_capabilities(previous)[HASH]})
    ranges = {(step12.KERNEL, name) for name in step12.RANGES}
    assert candidates and not ranges.intersection(tuple(row[2:4]) for row in candidates)
    withdrawn = {tuple(entry.split("!", 1)) for row in effects for entry in row[9].split("|") if entry}
    assert not ranges & withdrawn
    fe = {row[1]: row for row in effects if row[0] == "98 FE"}
    for image, pairs in imports.items():
        if not pairs & CRITICAL:
            continue
        row = fe[image]
        assert row[-1] == FE_CONDITION
        assert all(name not in row[9] for _, name in CRITICAL)
    assert fe["DRIVER/rthwcls.sys"][4:9] == (1, 1, 1, 0, 0)
    assert fe["SP3/ks.sys"][10] == "ntoskrnl.exe!SeAccessCheck"
    assert fe["SP3/portcls.sys"][9] == "ntoskrnl.exe!MmMapLockedPagesSpecifyCache"
    for pair in CRITICAL:
        row, = [row for row in candidates if row[0] == "98 FE" and row[2:4] == pair]
        assert row[4:7] == ("fingerprint-partial", "retain fingerprint gate", "fingerprint-partial")
    fe_summary, = [row for row in summaries if row[0] == "98 FE"]
    assert fe_summary[-4] == sum(row[-1] == FE_CONDITION and row[5] for row in fe.values())
    assert fe_summary[-2:] == (0, 0)


def adopted_static_modes(directory):
    audit, _, _ = providers()
    before, _, _ = matrix(audit.keys())
    binding_receipt(before)
    path = SRC / "w120/wkw120stubsys.c"
    source = path.read_text(encoding="ascii")
    entry = '    { "MmAdvanceMdl", (void *)&MmAdvanceMdl },\n'
    assert source.count(entry) == 1
    altered = directory / path.name
    for changed, rejected in (
        (source.replace(entry, "").replace("const WKPB_ENTRY Wk120Overrides[] = {\n",
                                          "const WKPB_ENTRY Wk120Overrides[] = {\n" + entry), "Wk120Overrides"),
        (source.replace(entry, ""), "Wk120Option"),
    ):
        altered.write_text(changed, encoding="ascii")
        try:
            binding_receipt(before, stub=altered)
        except AssertionError as exc:
            assert exc.args == (rejected,)
        else:
            raise AssertionError((ADVANCE, rejected, "alteration passed"))


def adopted_runtime_modes(directory):
    subprocess.run([sys.executable, str(SRC / "installer/mkw120sys.py"), "--out", str(directory)],
                   capture_output=True, check=True, timeout=300)
    generated = directory / "wkw120vxdlist.c"
    subprocess.run([sys.executable, "-I", "-B", str(SRC / "installer/wkw120list.py"),
                    str(generated)], check=True)
    kit = SRC / "qa/wkw120_host"
    flags = ["-D_NTDDK_", "-DWK_W120_REMOVE", "-DWKW120_TEST_HOOKS", "-DWK_W600_98", "-DWK_HOST_TEST", "-DWK_AVS_QUALIFICATION", "-DWK_AVS_QEMU_MAP98",
             "-include", str(kit / "ntddk.h"), "-I" + str(kit), "-I" + str(SRC / "include"), "-pthread"]
    helpers = (directory / "wkw120tab.c", generated, "kernel/wkw120mem.c", "kernel/wkw120opt.c", "kernel/wkw120mdl2k.c",
               "kernel/wkw120vxd.c", "kernel/wdm600.c", "kernel/wdmcpu.c",
               "kernel/wdxpversion.c", "kernel/wdmrtl.c", "kernel/wdmsvc.c", "kernel/wdmpower.c", "kernel/wdmext.c", "kernel/wdmrange.c",
               "kernel/wdmsd.c", "kernel/bitmap.c", "kernel/csq.c", "kernel/remove_lock.c", "kernel/wdremovedbg.c",
               "kernel/memory.c", "host/hmathc.c")
    args = ("wkw120.c", "wkw120_test.c")
    check(directory, "adopted 2000 control", args[0], None, None, args[1], flags, helpers=helpers)
    check(directory, "adopted default MDL leak", args[0],
          "return WkW120Table[i].In2000 == WK_W120_2000_OPTION_FORM && !WkW120OptedIn() ? NULL : W120Target[i];",
          "return W120Target[i];", args[1], flags, helpers=helpers, failure="lookup(&mdlName) == NULL")
    check(directory, "adopted opt-in MDL lost", args[0],
          "&& !WkW120OptedIn() ? NULL : W120Target[i];",
          "? NULL : W120Target[i];", args[1], flags, helpers=helpers,
          failure='lookup(&mdlName) == form("MmAdvanceMdl")')
    check(directory, "adopted hash skips native fold", args[0], "if (insensitive) c = WkW120UpcaseUnicodeChar(c);",
          "(void)insensitive;", args[1], flags, helpers=helpers, failure="upcaseCalls == (algorithm + 1) * 4")
    check(directory, "98 hash selects native fold", args[0],
          "    if (family98)\n        return (e->Approx & WK_W120_APPROX_98) ? approx : form;\n",
          "    if (family98 && !WkW120StrEq(e->Name, \"RtlHashUnicodeString\"))\n"
          "        return (e->Approx & WK_W120_APPROX_98) ? approx : form;\n",
          args[1], flags, helpers=helpers, failure="provider && (PVOID)provider == entry->Address")


def current_nt_level(directory):
    source = (SRC / "host/htree.c").read_text(encoding="ascii")
    before = "return optedLevel == WH_LEVEL_120 || optedLevel == 1 ? WH_LEVEL_120 : WH_LEVEL_HOST;"
    assert source.count(before) == 1
    # A prematurely required XP set is incomplete and suppresses 1.20.
    altered = source.replace(before, "return WH_LEVEL_HOST;")
    copy = directory / "htree.c"
    image = directory / "htree_test"
    for text in (source, altered):
        copy.write_text(text, encoding="ascii")
        subprocess.run([*CC, *FLAGS, "-I" + str(SRC / "host"), str(SRC / "qa/htree_test.c"),
                        str(copy), "-o", str(image)], check=True, capture_output=True, timeout=300)
        result = subprocess.run([str(image)], cwd=directory, capture_output=True, text=True, timeout=30)
        if text == source:
            result.check_returncode()
        else:
            assert result.returncode == 1 and "WhLevelImplemented(1) == 0x120" in result.stdout


def selftest():
    projected_mode_cases()
    landed_cases()
    with tempfile.TemporaryDirectory() as temp:
        adopted_static_modes(Path(temp))
        adopted_runtime_modes(Path(temp))
        current_vmm_modes(Path(temp))
        current_nt_level(Path(temp))
    print("wdxp_step3_gate_alter: adopted static/runtime MDL leaks, lost opt-in and both hash provider changes caught")
    print("wdxp_step3_gate_alter: default leak, lost opt-in, held bind, native replacement and early level cut caught")


if __name__ == "__main__":
    selftest()
