"""Altered copies of record 0183's floating point code: each must build and
then fail the named check of qa/hnpx_test.c or qa/hnpxtimer_text.py.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hnpxtimer_text  # noqa: E402

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"]

CASES = (
    ("flush skipped for a loaded thread", "    if (*state) return;", "    if (state) return;",
     "the interrupted state comes back"),
    ("owner left set", "    if (ops->Owner(ops->Context) == (void *)thread) ops->SetOwner(ops->Context, 0);\n", "",
     "after save: not the owner"),
    ("08h on a 3.51 row", "0x02d, 0x018, 0x0a },    /* 3.51 */", "0x02d, 0x018, 0x08 },    /* 3.51 */",
     "row 3.51"),
    ("fresh area keeps Cr0NpxState", "for (i = 0; i < WH_NPX_AREA; ++i) area[i] = 0;",
     "for (i = 0; i < WH_NPX_CR0_STATE; ++i) area[i] = 0;", "fresh area has no Cr0NpxState"),
    ("TS left clear", "| WH_NPX_TS | WH_NPX_MP |", "| WH_NPX_MP |", "after restore: not loaded, CR0 rule"),
    ("MP left clear", "| WH_NPX_TS | WH_NPX_MP |", "| WH_NPX_TS |", "pending exception at the first fwait, row 0"),
    ("restore frees before its checks", "    if (!entry) return WH_NPX_REJECTED;",
     "    if (!entry) { if (at) { *link = at->Next; ops->Free(ops->Context, at); } return WH_NPX_REJECTED; }",
     "valid restore after the refusals"),
    ("order check left out", "if (at->Thread == (void *)thread) break;", "if (at == save->Entry) break;",
     "restore order: older before newer refused"),
    ("the idle thread refused for its EM", "    if (!idle && ((ops->Cr0", "    if (((ops->Cr0",
     "a DPC over the idle thread is served, row 0"),
    ("the idle thread taken for another", "    idle = irql == 2 && (void *)thread == ops->Idle(ops->Context);", "    idle = 0;",
     "the idle thread's stack left as found"),
    ("registers lent where errors come by interrupt 13", "    if (idle && !(ops->Cr0(ops->Context) & WH_NPX_NE)) return WH_NPX_ILLEGAL;\n", "",
     "errors by interrupt 13: refused over the idle thread, nothing touched"),
    ("the lent registers not put back", "    ops->Frstor(ops->Context, entry->Image);\n", "",
     "the live registers as found"),
    ("the idle thread's CR0 not put back", "ops->SetCr0(ops->Context, cr0 | entry->Cr0);", "ops->SetCr0(ops->Context, cr0);",
     "CR0 over the idle thread as found"),
    ("row taken without the spill check", "p->SpilledState != row->NotLoaded || ", "",
     "probe step 4 spill"),
)

TEXT_CASES = (
    ("fwait before the save's fnsave", "host/hnpxtimer.c", "        mov ecx, area\n        fnsave [ecx]",
     "        mov ecx, area\n        fwait\n        fnsave [ecx]", "no fwait before the save's fnsave"),
    ("routines offered unverified", "host/hnpxtimer.c",
     '    if (npxVerified && !WhStrICmp(name, "KeSaveFloatingPointState"))',
     '    if (!WhStrICmp(name, "KeSaveFloatingPointState"))', "the routines offered only when verified"),
    ("checks not run at the start", "host/hwdm.c", "    WhNpxInit(nt);\n", "",
     "the floating point checks at the start"),
)


def selftest():
    original = (SRC / "host" / "hnpx.h").read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        image = folder / "hnpx_test"
        for name, old, new, expect in ((None, None, None, None),) + CASES:
            text = original
            if old is not None:
                assert original.count(old) == 1, name
                text = original.replace(old, new)
            (folder / "hnpx.h").write_text(text, encoding="ascii")
            subprocess.run([*CC, *FLAGS, "-I" + str(folder), str(SRC / "qa" / "hnpx_test.c"), "-o", str(image)],
                           check=True)
            run = subprocess.run([str(image)], capture_output=True, text=True, timeout=60)
            if name is None:
                assert run.returncode == 0, run.stdout
                continue
            assert run.returncode and ("FAIL " + expect) in run.stdout, (name, run.stdout)
    base = hnpxtimer_text.read()
    for name, path, old, new, expect in TEXT_CASES:
        texts = dict(base)
        assert texts[path].count(old) == 1, name
        texts[path] = texts[path].replace(old, new)
        try:
            hnpxtimer_text.check(texts)
        except AssertionError as error:
            assert str(error) == expect, (name, str(error))
        else:
            raise SystemExit("hnpx_alter: not caught: " + name)
    print(f"hnpx_alter: {len(CASES) + len(TEXT_CASES)} altered copies caught")


if __name__ == "__main__":
    selftest()
