# Host wrapper tests of hwdm.c with native services modelled by hwdm_test.c.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import pathlib
import re
import sys
import subprocess
import tempfile


def selftest():
    root = pathlib.Path(__file__).resolve().parents[1]
    text = (root / "host/hwdm.c").read_text()
    # Exercise the actual wrapper bodies; omit unrelated NT services.
    cache = text[text.index("static FAST_MUTEX sdMutex;"):text.index("void WkRtlPureCall")]
    mdl = text[text.index("static KSPIN_LOCK mdlLock;"):text.index("/* MmAllocatePagesForMdl, MmFreePagesFromMdl")]
    init = text[text.index("NTSTATUS WhWdmInit(VOID)"):text.index("/* The host's load has failed")]
    assert init.index("sdInitialize();") < init.index("status = create(")
    assert "sdState" not in cache
    build = root / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "hwdm_under_test.h").write_text(cache + mdl)
        binary = tmp / "hwdm_test"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-pthread",
                        "-I" + str(tmp), str(root / "qa/hwdm_test.c"), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=60)


def irp_resolver_source():
    root = pathlib.Path(__file__).resolve().parents[1]
    wdm = (root / "host/hwdm.c").read_text(encoding="ascii")
    resolver = (root / "host/hexport.c").read_text(encoding="ascii")
    assert resolver.index("p = nt3IrpOverride(name)") < resolver.index('p = real("ntoskrnl.exe", name)')
    print(re.search(r"^const WH_EXPORT WhNt3IrpOverride\[\] = \{.*?^\};",
                    wdm, re.MULTILINE | re.DOTALL).group())
    for name in ("lookup", "nt3IrpOverride"):
        print(re.search(r"^static PVOID " + name + r"\(.*?^\}",
                        resolver, re.MULTILINE | re.DOTALL).group())


if __name__ == "__main__":
    if sys.argv[1:] == ["--irp-resolver-source"]:
        irp_resolver_source()
    else:
        selftest()
