"""Check that the shared services test catches WMI fallback regressions.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
SERVICE = SRC / "kernel/wdmsvc.c"
CASES = (
    ("return WK_STATUS_WMI_GUID_NOT_FOUND;", "return STATUS_INVALID_HANDLE;",
     '((OPEN)find("IoWMIOpenBlock"))'),
    ('{ "IoWMISetNotificationCallback", (void *)wmiNoBlock3 },', '',
     "IoWMISetNotificationCallback not exported"),
    ('{ "IoWMIExecuteMethod", (void *)wmiNoBlock6 },',
     '{ "IoWMIExecuteMethod", (void *)wmiNoBlock3 },',
     "IoWMIExecuteMethod arity"),
)
ABI = """
typedef NTSTATUS (NTAPI *WMI_OPEN)(GUID *, ULONG, PVOID *);
typedef NTSTATUS (NTAPI *WMI_CALL3)(PVOID, PVOID, PVOID);
typedef NTSTATUS (NTAPI *WMI_CALL6)(PVOID, PVOID, PVOID, PVOID, PVOID, PVOID);
_Static_assert(_Generic(&ioWMIOpenBlock, WMI_OPEN: 1, default: 0), "IoWMIOpenBlock arity");
"""


def build(cc, source, target, abi=False):
    flags = ["-DWK_HOST_TEST", "-DWK_HOST", "-DWK_CPU_SERVICE_TEST",
             "-Ikernel", "-Iinclude", "-Iqa/vmm_wdm_host", "-std=c11",
             "-Wall", "-Wextra", "-Werror", "-O2"]
    inputs = ["-fsyntax-only", str(source)] if abi else [
        "-pthread", "qa/wdmsvc_test.c", str(source), "kernel/wdmpower.c",
        "kernel/wdmnotify.c", "-o", str(target)]
    return subprocess.run([*cc, *flags, *inputs], cwd=SRC, text=True, capture_output=True, timeout=120)


def probe(text):
    for name, signature in (("IoWMIQueryAllData", "WMI_CALL3"),
                            ("IoWMISetNotificationCallback", "WMI_CALL3"),
                            ("IoWMIExecuteMethod", "WMI_CALL6")):
        name_prefix = '{ "' + name + '", (void *)'
        handler = text.split(name_prefix, 1)[1].split(" ", 1)[0]
        yield f'_Static_assert(_Generic(&{handler}, {signature}: 1, default: 0), "{name} arity");\n'


def selftest():
    original = SERVICE.read_text(encoding="ascii")
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="wdmsvc-wmi-") as temporary:
        source = Path(temporary) / SERVICE.name
        target = Path(temporary) / "wdmsvc_test"
        source.write_text(original + ABI + "".join(probe(original)), encoding="ascii")
        result = build(cc, source, target, abi=True)
        assert result.returncode == 0, result.stderr
        for before, after, diagnostic in CASES:
            assert original.count(before) == 1, before
            mutated = original.replace(before, after)
            abi = diagnostic.endswith(" arity")
            if abi:
                mutated += ABI + "".join(probe(mutated))
            source.write_text(mutated, encoding="ascii")
            result = build(cc, source, target, abi)
            if abi:
                assert result.returncode == 1 and diagnostic in result.stderr, result
            else:
                assert result.returncode == 0, result.stderr
                result = subprocess.run([str(target)], capture_output=True, text=True, timeout=120)
                assert result.returncode == 1 and diagnostic in result.stdout, result
            print(diagnostic)


if __name__ == "__main__":
    selftest()
