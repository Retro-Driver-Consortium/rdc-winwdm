"""Verify that production affinity, DPC and observed-value changes fail tests.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import sys
import tempfile

from wdxp_step1_alter import SRC, check
from wdxp_step6_manifest import check_importance_fallback


def selftest():
    flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa/vmm_sched_host"), "-I" + str(SRC / "include")]
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "active affinity control", "vxd_obj.c", None, None, "vmm_obj_test.c", flags, helpers=("host/hmathc.c",))
        check(directory, "wrong active processor bit", "vxd_obj.c",
              "keQueryActiveProcessors(VOID) { return 1; }",
              "keQueryActiveProcessors(VOID) { return 2; }",
              "vmm_obj_test.c", flags, helpers=("host/hmathc.c",), failure='find("KeQueryActiveProcessors"))() == 1')
        check(directory, "DPC importance control", "vxd_sched.c", None, None,
              "vmm_sched_test.c", flags, helpers=("host/hmathc.c",))
        check(directory, "low DPC incorrectly requests a pass below the queue threshold", "vxd_sched.c",
              "dpcDepth >= WK_DPC_QUEUE_DEPTH || dpcRequestRate < WK_DPC_MINIMUM_RATE",
              "dpcDepth >= WK_DPC_QUEUE_DEPTH || dpcRequestRate >= WK_DPC_MINIMUM_RATE",
              "vmm_sched_test.c", flags, helpers=("host/hmathc.c",),
              failure="passRequests == before + (i == 3)")
        check(directory, "DPC target gated by the option", "vxd_sched.c",
              'if (same(name, "KeSetTargetProcessorDpc"))',
              'if (optedIn && same(name, "KeSetTargetProcessorDpc"))',
              "vmm_sched_test.c", flags, helpers=("host/hmathc.c",), failure="target != NULL")

        host = SRC / "host/hkernel2.c"
        check_importance_fallback(host)
        original = host.read_text(encoding="ascii")
        entry = '    E("KeSetImportanceDpc", keSetImportanceDpc),\n'
        assert original.count(entry) == 1
        altered = directory / host.name
        altered.write_text(original.replace(entry, ""), encoding="ascii")
        try:
            check_importance_fallback(altered)
        except AssertionError as error:
            assert str(error) == "missing default NT DPC importance fallback"
        else:
            raise AssertionError("removing the NT DPC importance fallback passed")

        cx8_flags = ["-m32", "-march=pentium", "-pthread", "-DWK_XP_CX8_HOST_TEST",
                     "-I" + str(SRC / "qa/vmm_hio_host"), "-I" + str(SRC / "include")]
        helpers = ("kernel/vxd_lookup.c", "kernel/wdmcpu.c", "kernel/vxd_uuid.c", "kernel/wdmrtl.c", "kernel/wdmsd.c", "host/hmathc.c")
        check(directory, "CX8 refusal control", "vxd_approx.c", None, None,
              "vmm_approx_test.c", cx8_flags, helpers=helpers)
        check(directory, "CX8 old value control", "vxd_approx.c", None, None,
              "vmm_approx_test.c", cx8_flags, helpers=helpers, args=("cx8",))
        check(directory, "compare-exchange returns the replacement", "vxd_approx.c",
              "return WkCcCompareExchange64(destination, *exchange, *comparand);",
              "(void)WkCcCompareExchange64(destination, *exchange, *comparand); return *exchange;",
              "vmm_approx_test.c", cx8_flags, helpers=helpers, args=("cx8",),
              failure="compare(&value, &exchange, &expected) == expected")
        subprocess.run([sys.executable, str(SRC / "installer/mkw120sys.py"),
                        "--out", str(directory)], capture_output=True, check=True)
        generated = directory / "wkw120vxdlist.c"
        subprocess.run([sys.executable, "-I", "-B", str(SRC / "installer/wkw120list.py"),
                        str(generated)], check=True)
        kit = SRC / "qa/wkw120_host"
        supplement_flags = ["-D_NTDDK_", "-DWK_W120_REMOVE", "-DWKW120_TEST_HOOKS", "-DWK_W600_98", "-DWK_HOST_TEST", "-DWK_AVS_QUALIFICATION",
                            "-DWK_AVS_QEMU_MAP98", "-include", str(kit / "ntddk.h"),
                            "-I" + str(kit), "-I" + str(SRC / "include"), "-pthread"]
        supplement_helpers = (
            directory / "wkw120tab.c", generated, "kernel/wkw120mem.c", "kernel/wkw120opt.c", "kernel/wkw120mdl2k.c",
            "kernel/wkw120vxd.c", "kernel/wdm600.c", "kernel/wdmcpu.c",
            "kernel/wdxpversion.c", "kernel/wdmrtl.c", "kernel/wdmsvc.c", "kernel/wdmpower.c", "kernel/wdmext.c", "kernel/wdmrange.c",
            "kernel/wdmsd.c", "kernel/bitmap.c", "kernel/csq.c", "kernel/remove_lock.c", "kernel/wdremovedbg.c",
            "kernel/memory.c", "host/hmathc.c",
        )
        check(directory, "exchange-add control", "wkw120.c", None, None,
              "wkw120_test.c", supplement_flags, helpers=supplement_helpers)
        check(directory, "exchange-add returns the new value", "wkw120.c",
              "if (observed == before) return observed;", "if (observed == before) return updated;",
              "wkw120_test.c", supplement_flags, helpers=supplement_helpers,
              failure="add(&value, 1) == 2147483647L")
    print("wdxp_step6_alter: default DPC target gate and missing NT importance fallback caught")
    print("wdxp_step6_alter: wrong affinity bit, DPC importance, compare-exchange and exchange-add results caught")


if __name__ == "__main__":
    selftest()
