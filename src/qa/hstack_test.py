# The driver host's registry writes with little kernel stack left (design
# record 0204): hstack_test.c over the routines of hkernel.c.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]


def extract():
    host = (SRC / "host/host.h").read_text(encoding="ascii")
    pure = (SRC / "host/hpure.h").read_text(encoding="ascii")
    kernel = (SRC / "host/hkernel.c").read_text(encoding="ascii")
    parts = re.findall(r"^#define WH_(?:INTERFACE_STACK|STACK_MARGIN) [^\n]*$", host, re.M)
    parts.append(re.search(r"^static __inline int WhReadOnNewThread\(.*?^\}", pure, re.M | re.S)[0])
    first = kernel.index("    NTSTATUS (*Action)(PVOID);\n") - len("typedef struct {\n")
    last = kernel.index("NTSTATUS WhOpenKey(PHANDLE key,", first)
    parts.append(kernel[first:last])
    parts.append(re.search(r"^NTSTATUS WhSetValue\(.*?^\}", kernel, re.M | re.S)[0])
    return "\n\n".join(parts) + "\n"


def main():
    code = extract()
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as path:
        path = Path(path)
        exe = path / ("hstack_test.exe" if os.name == "nt" else "hstack_test")

        def run(text):
            (path / "hstack_under_test.h").write_text(text, encoding="ascii")
            subprocess.run(cc + ["-D__inline=__inline__", "-std=gnu89", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wno-unused-parameter",
                                 "-Wno-unused-variable", "-Wno-unused-but-set-variable",
                                 "-O2", "-I", str(path), str(SRC / "qa/hstack_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        assert result.returncode == 0, result.stdout or result.stderr
        print(result.stdout, end="")
        altered = (
            ("return left < margin;", "return left <= margin;"),
            ("if (!WhReadOnNewThread(WhStackLeft(), margin)) return action(context);", "return action(context);"),
            ("    return runRelayed(action, context);", "    return runRelayed(action, context) < 0 ? action(context) : 0;"),
            ("    if (relay.Raised) ExRaiseStatus(relay.Code);\n", ""),
            ("        relay->Raised = TRUE;\n", ""),
            (" || IoGetCurrentProcess() != PsInitialSystemProcess", ""),
            ("if (!key || !name || !WhKeyWriteNeedsThread()) return ZwSetValueKey", "return ZwSetValueKey"),
            ("if (!WhKeyWriteNeedsThread()) return ZwCreateKey", "return ZwCreateKey"),
            ("if (!key || !WhKeyWriteNeedsThread()) return ZwFlushKey(key);", "return ZwFlushKey(key);"),
            ("    r.Type = options;", "    r.Type = 0;"),
            ("return WhCreateKey(key, access,", "return ZwCreateKey(key, access,"),
            ("return WhSetValueKey(key, &value, 0, type", "return ZwSetValueKey(key, &value, 0, type"),
            ("    r.Bytes = bytes;", "    r.Bytes = 0;"),
        )
        for old, new in altered:
            assert code.count(old) == 1, old
            assert run(code.replace(old, new)).returncode == 1, old
        print("hstack_test: %d altered copies caught" % len(altered))


if __name__ == "__main__":
    main()
