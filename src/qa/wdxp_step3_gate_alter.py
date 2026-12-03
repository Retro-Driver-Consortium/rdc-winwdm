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
    ADVANCE, HAL_TABLE, binding_receipt, can_gate, check_modes, loss_flags, matrix, projection, providers,
)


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
    helpers = ("kernel/vxd_lookup.c", "kernel/wdmcpu.c")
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
                   capture_output=True, check=True, timeout=30)
    kit = SRC / "qa/wkw120_host"
    flags = ["-D_NTDDK_", "-DWKW120_TEST_HOOKS", "-DWK_AVS_QUALIFICATION", "-DWK_AVS_QEMU_MAP98",
             "-include", str(kit / "ntddk.h"), "-I" + str(kit), "-I" + str(SRC / "include"), "-pthread"]
    helpers = (directory / "wkw120tab.c", "kernel/wkw120opt.c", "kernel/wdmcpu.c",
               "kernel/wdxpversion.c", "kernel/wdmrtl.c", "kernel/wdmsvc.c", "kernel/wdmext.c",
               "kernel/wdmsd.c", "kernel/bitmap.c", "kernel/csq.c", "kernel/remove_lock.c",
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
    before = "return optedIn ? (WH_WDM_MAJOR << 8 | WH_WDM_MINOR_OPTED) : WH_LEVEL_HOST;"
    assert source.count(before) == 1
    # A prematurely required XP set is incomplete and suppresses 1.20.
    altered = source.replace(before, "(void)optedIn; return WH_LEVEL_HOST;")
    copy = directory / "htree.c"
    image = directory / "htree_test"
    for text in (source, altered):
        copy.write_text(text, encoding="ascii")
        subprocess.run([*CC, *FLAGS, "-I" + str(SRC / "host"), str(SRC / "qa/htree_test.c"),
                        str(copy), "-o", str(image)], check=True, capture_output=True, timeout=30)
        result = subprocess.run([str(image)], cwd=directory, capture_output=True, text=True, timeout=30)
        if text == source:
            result.check_returncode()
        else:
            assert result.returncode == 1 and "WhLevelImplemented(1) == 0x120" in result.stdout


def selftest():
    projected_mode_cases()
    with tempfile.TemporaryDirectory() as temp:
        adopted_static_modes(Path(temp))
        adopted_runtime_modes(Path(temp))
        current_vmm_modes(Path(temp))
        current_nt_level(Path(temp))
    print("wdxp_step3_gate_alter: adopted static/runtime MDL leaks, lost opt-in and both hash provider changes caught")
    print("wdxp_step3_gate_alter: default leak, lost opt-in, held bind, native replacement and early level cut caught")


if __name__ == "__main__":
    selftest()
