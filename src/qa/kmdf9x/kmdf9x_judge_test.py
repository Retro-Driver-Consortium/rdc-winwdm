"""Host test of kmdf9x_judge.py (no guest).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kmdf9x_judge as J  # noqa: E402

BS = chr(92)
NODE = "ROOT" + BS + "*WWKMDF" + BS + "0000"
GOOD_CMST = "CONFIGMG devnode %s result 0 status 180a62cf problem 0\nWWCMST: 1 devnode(s) walked, 1 shown\n" % NODE
BAD_CMST = "CONFIGMG devnode %s result 0 status 088006a5 problem 2\n" % NODE
LAY = "Laid.\nerrorlevel-after-install-9\n"
DIR = "WDFLDR.SYS\nWDF01000.SYS\n"
BOUND = "WdfLdr: WdfVersionBind - Returning with Status 0x0\nWdf01000: LibraryRegisterClient: exit: status 0\n"
INIT = "WKW120: Device_Init\n" + BOUND


def failed(res):
    return [n for n, ok, _ in res if ok is False]


def main():
    assert not failed(J.judge("98se", INIT, GOOD_CMST, LAY, DIR))
    mapped = "WKW120: KMDF image C:\\WKWDF\\wdfldr.sys base 0xC29C7AC0 size 0x00012000\n"
    assert not failed(J.judge("98se", INIT + mapped, GOOD_CMST, LAY, DIR))
    assert not failed(J.judge("98se", INIT, BAD_CMST, LAY, DIR))  # the start needs the device: informational
    assert not failed(J.judge("95osr2", BOUND, "FAIL no CFGMGR32.DLL\n", LAY, DIR))
    assert "kmdf_bind" in failed(J.judge("98se", "WKW120: Device_Init\n", GOOD_CMST, LAY, DIR))
    assert "library_registered" in failed(J.judge("98se", "WKW120: Device_Init\nWdfLdr: WdfVersionBind - Returning with Status 0x0\n", GOOD_CMST, LAY, DIR))
    assert "files_laid" in failed(J.judge("98se", INIT, GOOD_CMST, LAY, "WDFLDR.SYS\n"))
    assert "device_init" in failed(J.judge("98se", "", GOOD_CMST, LAY, DIR))
    assert "no_kmdf_failure_line" in failed(J.judge("98se", INIT + "WKW120: KMDF invalid mapped image C:\\WKWDF\\wdfldr.sys\n", GOOD_CMST, LAY, DIR))
    assert not failed(J.judge("98se", INIT + "WdfLdr: FxLdrQueryData - ERROR: ZwQueryValueKey failed with status 0xc0000034\n", GOOD_CMST, LAY, DIR))
    assert "no_kmdf_failure_line" in failed(J.judge("98se", INIT + "WdfLdr: FxLdrQueryData - ERROR: ZwQueryValueKey failed with status 0xc0000022\n", GOOD_CMST, LAY, DIR))
    lookup = "WDFLDR: FXLDRQUERYDATA - ERROR: ZWQUERYVALUEKEY FAILED WITH STATUS 0XC0000034"
    assert not failed(J.judge("98se", INIT + lookup + "\n", GOOD_CMST, LAY, DIR))
    assert "no_kmdf_failure_line" in failed(J.judge("98se", INIT + lookup + "0\n", GOOD_CMST, LAY, DIR))
    bind_failed = ("WdfLdr: FxLdrQueryData - ERROR: ZwQueryValueKey failed with status 0xc0000034\n"
                   "WdfLdr: WdfVersionBind - Returning with Status 0xc000009a\n")
    assert "no_kmdf_failure_line" in failed(J.judge("98se", INIT + bind_failed, GOOD_CMST, LAY, DIR))
    assert not failed(J.judge("98se", INIT + "WdfLdr: WdfVersionBind - Returning with Status 0x0\n", GOOD_CMST, LAY, DIR))
    # 98 and Me: WKW120.VXD's own result lines stand for wdfldr's DbgPrint lines; never on 95.
    wkw = "WKW120: Device_Init\nWKW120: KMDF WdfRegisterLibrary returned 0\nWKW120: KMDF WdfVersionBind returned 0\n"
    assert not failed(J.judge("98se", wkw, GOOD_CMST, LAY, DIR))
    assert not failed(J.judge("me", wkw, GOOD_CMST, LAY, DIR))
    assert {"kmdf_bind", "library_registered"} <= set(failed(J.judge("95osr2", wkw, "FAIL no CFGMGR32.DLL\n", LAY, DIR)))
    only_bind = "WKW120: Device_Init\nWKW120: KMDF WdfVersionBind returned 0\n"
    assert failed(J.judge("98fe", only_bind, GOOD_CMST, LAY, DIR)) == ["library_registered"]
    class_only = "WKW120: Device_Init\nWKW120: KMDF WdfRegisterLibrary returned 0\nWKW120: KMDF WdfVersionBindClass returned 0\n"
    assert "kmdf_bind" in failed(J.judge("98se", class_only, GOOD_CMST, LAY, DIR))
    bad = "WKW120: Device_Init\nWKW120: KMDF WdfRegisterLibrary returned 0\nWKW120: KMDF WdfVersionBind returned -1073741670\n"
    assert {"kmdf_bind", "no_kmdf_failure_line"} <= set(failed(J.judge("98se", bad, GOOD_CMST, LAY, DIR)))
    assert "extractor_exit_0" in failed(J.judge("98se", INIT, GOOD_CMST, "errorlevel-after-install-9\nnonzero\n", DIR))
    plain = b"KMDFT PNP SUMMARY pass=%d fail=%d\n\0"
    e9 = plain + b"KMDFT PNP SUMMARY pass=\0"
    assert not J.has_e9_pnp_summary(plain)
    assert J.has_e9_pnp_summary(e9)

    summary = "KMDFT PNP SUMMARY pass=7 fail=0\n"
    assert not failed(J.judge("98se", INIT + summary, GOOD_CMST, LAY, DIR, require_pnp_summary=True))
    for debug in (INIT, INIT + "KMDFT PNP SUMMARY pass=0 fail=0\n",
                  INIT + "KMDFT PNP SUMMARY pass=7 fail=1\n",
                  INIT + "KMDFT PNP SUMMARY pass=7 fail=",
                  INIT + summary + "KMDFT PNP SUMMARY pass=8 fail=1\n"):
        assert failed(J.judge("me", debug, GOOD_CMST, LAY, DIR, require_pnp_summary=True)) == ["pnp_summary"]
    print("kmdf9x_judge_test: ok")


if __name__ == "__main__":
    main()
