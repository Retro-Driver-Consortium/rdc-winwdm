"""Power requests against a removal: the host's power queue (host/hkernel.c)
over the PortCls adapter's dispatch and removal (host/pcadapter.c), and
altered copies, each of which must fail in the check named (design record
0185, section 1.7).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
TRY = re.compile(r"^( *)__try \{\n(.*?)^\1\} __finally \{\n(.*?)^\1\}\n", re.M | re.S)
GATE = "    if (!enterLower(dev)) return complete(irp, STATUS_DELETE_PENDING, 0);\n"
CASES = (
    ("power forwarded after the detach", "    BOOLEAN refused = FALSE;\n" + GATE, "    BOOLEAN refused = FALSE;\n    ++dev->LowerCalls;\n",
     "!lowerDevice.Gone"),
    ("the removal does not wait", "    if (wait) WhWaitForSingleObject(&dev->LowerIdle, Executive, KernelMode, FALSE, NULL);\n",
     "    (void)wait;\n    (void)WhWaitForSingleObject;\n", "!detaches && waiting"),
    ("the way closed after the detach", (("    closeLower(dev);\n", ""),
     ("    IoDetachDevice(dev->Next);\n", "    IoDetachDevice(dev->Next);\n    closeLower(dev);\n")), None, "!detaches && waiting"),
    ("the last call does not tell the removal", "if (!--dev->LowerCalls && dev->LowerClosed) KeSetEvent",
     "if (!--dev->LowerCalls && !dev->LowerClosed) KeSetEvent", ""),
    ("the queue's hold let go before the call", "    ObReferenceObjectByPointer(device, 0, NULL, KernelMode);\n",
     "", "device->Refs > 0"),
)


def functions(text, names):
    return "\n".join(re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)\n\{.*?^\}", text, re.M | re.S)[0]
                     for name in names.split())


def seh(text):
    """The compiler's __try and __finally as the test's (raiseIt)."""
    text = TRY.sub(lambda t: "    {\n    FRAME f;\n    int unwinding = SEH_ENTER(&f);\n    if (!unwinding) {\n" + t[2] +
                   "    }\n    SEH_LEAVE(&f);\n" + t[3] + "    if (unwinding) raiseIt();\n    }\n", text)
    assert "__try" not in text and "__finally" not in text
    return text


def unguarded(text, at):
    """The at'th admission given back only when its call returns."""
    t = list(TRY.finditer(text))[at]
    return text[:t.start()] + t[2] + t[3] + text[t.end():]


def main():
    kernel = (SRC / "host/hkernel.c").read_text(encoding="ascii")
    adapter = (SRC / "host/pcadapter.c").read_text(encoding="ascii")
    start = kernel.index("typedef struct {\n    WH_POWER_ENTRY Entry;")
    code = functions(adapter, "complete enterLower leaveLower closeLower forwardSync passDown forward setPower "
                     "dispatchPower removeAdapter")
    code += "\n" + kernel[start:kernel.index("static VOID NTAPI poStartNextPowerIrp(PIRP irp)", start)]
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="hpower-") as temporary:
        temporary = Path(temporary)
        binary = temporary / "hpower_teardown_test"

        def run(text):
            (temporary / "hpower_teardown_under_test.h").write_text(seh(text), encoding="ascii")
            subprocess.run([*cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-clobbered", "-O2", "-pthread", "-I", str(temporary),
                            "-Ihost", "qa/hpower_teardown_test.c", "-o", str(binary)], cwd=SRC, check=True, timeout=120)
            try:
                return subprocess.run([str(binary)], capture_output=True, text=True, timeout=5)
            except subprocess.TimeoutExpired:
                return subprocess.CompletedProcess([], 2, "", "")

        result = run(code)
        print(result.stdout, end="")
        assert result.returncode == 0, result
        for name, before, after, diagnostic in CASES:
            text = code
            for old, new in before if after is None else ((before, after),):
                assert text.count(old) == 1, (name, old)
                text = text.replace(old, new)
            result = run(text)
            assert result.returncode == (1 if diagnostic else 2) and diagnostic in result.stdout, (name, result)
        tries = len(TRY.findall(code))
        assert tries == code.count("enterLower(dev)") == 3
        for at in range(tries):
            result = run(unguarded(code, at))
            assert result.returncode == 1 and "!adapter.LowerCalls" in result.stdout, ("unwound", at, result)
    print("hpower_teardown_test: %d altered copies caught" % (len(CASES) + tries))


if __name__ == "__main__":
    main()
