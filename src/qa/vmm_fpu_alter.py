"""Show that the checks of design record 0184 reject altered code.

Each altered copy must build and then fail its named check: the C copies of
kernel/vxd_fpu.c, vxd_timeres.c and vxd_sched.c in vmm_fpu_test,
vmm_timeres_test and vmm_sched_test's runs; the assembler and wrapper
copies in vxd_fpgate_test's checks; the loader copy in vmm_95ke_test's run.
A copy that does not build, that passes, or that fails elsewhere fails this
script.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import vxd_fpgate_test  # noqa: E402
import vmm_95ke_test  # noqa: E402

SRC = Path(__file__).resolve().parents[1]
CC = [os.environ.get("CC", "cc"), "-DWK_HOST_TEST", "-Ikernel", "-Iinclude", "-std=c11", "-Wall",
      "-Wextra", "-Werror", "-O2"]

# (what, file, text, altered text, the failing check's text)
C_COPIES = (
    ("the kept bits not given back", "vxd_fpu.c",
     "WkPlatFpuGive(e->Block, e->Kept);", "WkPlatFpuGive(e->Block, 0);",
     "(cr0 & WK_CR0_TS) && !(cr0 & WK_CR0_NE)"),
    ("no LIFO check", "vxd_fpu.c",
     "if (index != WkFpuDepth - 1 || buffer[0]", "if (buffer[0]",
     "restoreStops(a) && stopKind == 0 && stopP3 == 0"),
    ("a restore of a buffer never saved succeeds", "vxd_fpu.c",
     "    if (index == 0xffffffffUL) {\n        WkPlatRestore(flags);\n        return WK_ILLEGAL_FLOAT_CONTEXT;",
     "    if (index == 0xffffffffUL) {\n        WkPlatRestore(flags);\n        return STATUS_SUCCESS;",
     "WkVxdKeRestoreFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT"),
    ("no IRQL check at the restore", "vxd_fpu.c",
     "if (e->Irql != WkIrql) {", "if (0) {",
     "restoreStops(a) && stopKind == 1 && stopP2 == DISPATCH_LEVEL"),
    ("a save allowed at PASSIVE_LEVEL", "vxd_fpu.c",
     "if (WkIrql != DISPATCH_LEVEL || !usable", "if (WkIrql > DISPATCH_LEVEL || !usable",
     "WkVxdKeSaveFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT && !WkFpuDepth && !a[0]"),
    ("a save allowed above DISPATCH_LEVEL", "vxd_fpu.c",
     "if (WkIrql != DISPATCH_LEVEL || !usable", "if (WkIrql < DISPATCH_LEVEL || !usable",
     "WkVxdKeSaveFloatingPointState(a) == WK_ILLEGAL_FLOAT_CONTEXT && !WkFpuDepth\n"),
    ("no TS check", "vxd_fpu.c",
     "if (WkPlatFpuTsSet()) {", "if (0) {",
     "restoreStops(a) && stopKind == WK_FPU_STOP_CHANGED && stopP2 == 3"),
    ("no VM check", "vxd_fpu.c",
     "if (e->Vm != now) {", "if (0) {",
     "restoreStops(a) && stopKind == WK_FPU_STOP_CHANGED && stopP2 == 1"),
    ("a second save into an active buffer", "vxd_fpu.c",
     "if (findEntry(buffer) != 0xffffffffUL) {", "if (0) {",
     "saveStops(a) && stopKind == 0 && stopP3 == 1"),
    ("VMCPD's version not tested", "vxd_fpu.c",
     "if (!coprocessor || ((version >> 8) & 0xffUL) != 4) usable = FALSE;", "(void)coprocessor;",
     ": !usable\n"),
    ("a Begin after a failed End", "vxd_timeres.c",
     "            logOnce(0, \"WINWDM: VTD_End_Min_Int_Period failed\\r\\n\");\n            return FALSE;\n        }\n        setHeld(0);\n    }",
     "            logOnce(0, \"WINWDM: VTD_End_Min_Int_Period failed\\r\\n\");\n        }\n        setHeld(0);\n    }",
     "SEQUENCE(\"B10 E10 \") && heldMs == 10"),
    ("no stopping check before the Begin", "vxd_timeres.c",
     "    if (isStopping()) return TRUE;\n    if (WkVtdBeginMinPeriod(target)) {",
     "    if (WkVtdBeginMinPeriod(target)) {",
     "SEQUENCE(\"B10 E10 \") && !heldMs && !busy"),
    ("a refused call counted", "vxd_timeres.c",
     "if (WkIrql > APC_LEVEL || !(flags", "if (!(flags",
     "SET(2) == 550000 && !count && SEQUENCE(\"\")"),
    ("a repeat after a failure", "vxd_timeres.c",
     "if (target != heldMs && ok && passes", "if (target != heldMs && (ok || 1) && passes",
     "SEQUENCE(\"B10 E10 \") && heldMs == 10"),
    ("no lower limit", "vxd_timeres.c",
     "    if (asked < fastestMs) asked = fastestMs;\n", "",
     "WkVxdSetTimerResolution(5000, TRUE) == 10000 && SEQUENCE(\"B1 \")"),
    ("the exit calls the VTD during a call", "vxd_timeres.c",
     "    if (inProgress) {\n", "    if (inProgress && 0) {\n",
     "SEQUENCE(\"B10 E10 \") && !heldMs && !busy"),
    ("no pass guard", "vxd_sched.c",
     "    if (WkFpuDepth) {\n        ++WkFpuPassRefusals;", "    if (0) {\n        ++WkFpuPassRefusals;",
     "WkSchedPass() && !fpuDpcRan"),
    ("no switch guard", "vxd_sched.c",
     "    if (WkFpuDepth) fpuStop(0x100,", "    if (0) fpuStop(0x100,",
     "fpuStops[0x100] >= 1"),
    ("the queue drained inside a pair", "vxd_sched.c",
     "    if (WkFpuDepth && dpcQueue.Flink != &dpcQueue) {", "    if (0) {",
     "fpuStops[0x100] == 1 && !fpuDpcRan"),
    ("no DPC check", "vxd_sched.c",
     "if (WkFpuDepth > depth) fpuStop(0x102,", "if (WkFpuDepth > depth && 0) fpuStop(0x102,",
     "fpuDpcRan == 2 && fpuStops[0x102] == 1"),
    ("no thread-end check", "vxd_sched.c",
     "    if (WkFpuDepth) fpuStop(0x103,", "    if (0) fpuStop(0x103,",
     "fpuStops[0x103] == 1"),
)

GATE_COPIES = (
    ("a raw int 20h without FPGATE", "vxd.asm",
     "    FPGATE 00010053h\n    int 20h", "    int 20h", "int 20h of 00010053h is not gated"),
    ("VXDCALL ungated", "vxd_seh.inc",
     "    FPGATE %2\n    int 20h", "    int 20h", "VXDCALL does not gate its int 20h"),
    ("a service called as int 0x20", "vxd.asm",
     "    FPGATE 00010053h\n    int 20h", "    int 0x20", "is not written int 20h"),
    ("a service called behind a label", "vxd.asm",
     "    FPGATE 00010053h\n    int 20h", ".call: int 20h", "is not written int 20h"),
    ("a service called as data", "vxd.asm",
     "    FPGATE 00010053h\n    int 20h", "    dw 0x20cd", "an int written as data"),
    ("a service called as data worked out", "vxd.asm",
     "    FPGATE 00010053h\n    int 20h", "    db 0xcd, 0x10 + 0x10", "a data operand to work out"),
    ("a refusal that answers success", "vxd_plat.asm",
     "    mov eax, 80000000h\n    ret\n", "    xor eax, eax\n    ret\n", "WkPlatFpuTake is not the record's sequence"),
    ("an entry that returns with a pair open", "vxd_plat.asm",
     "    call _WkPlatOnEvent\n    popad\n    FPLEAVE\n", "    call _WkPlatOnEvent\n    popad\n",
     "the entry event_thunk returns without FPLEAVE"),
    ("TS left set at the save", "vxd_plat.asm",
     "    and edx, ~8\n    or edx, 20h\n    mov cr0, edx\n    mov edx, [esp+4]\n    fnsave",
     "    or edx, 20h\n    mov cr0, edx\n    mov edx, [esp+4]\n    fnsave", "WkPlatFpuTake is not the record's sequence"),
    ("FRSTOR before FNINIT", "vxd_plat.asm",
     "_WkPlatFpuGive:\n    fninit\n    mov edx, [esp+4]\n    frstor [edx]",
     "_WkPlatFpuGive:\n    mov edx, [esp+4]\n    frstor [edx]\n    fninit",
     "WkPlatFpuGive does not initialise before FRSTOR"),
    ("no no-switch signal", "vxd.asm",
     "    VMMINT 00010131h                    ; Signal_Semaphore_No_Switch\n", "",
     "the semaphore signal has no no-switch form inside a pair"),
    ("Wait_Semaphore marked free", "vxd_fpgate.inc",
     "%define FPFREE_00010000h", "%define FPFREE_00010027h\n%define FPFREE_00010000h",
     "free marks differ from record 0184"),
    ("a wrapper that calls the VMM", "vxd_plat.c",
     "return bytes && !WK_FPU_OPEN() ? WkVmmHeapAllocate", "return bytes ? WkVmmHeapAllocate",
     "WkPlatAllocate does not refuse inside a pair"),
)

LOADER_COPIES = (
    ("ExSetTimerResolution bound for HAL.DLL", "return !halModule && (optedIn || WkVxd95ExecutiveDefault(name)) ? a : NULL;",
     "return optedIn || WkVxd95ExecutiveDefault(name) ? a : NULL;", '!WkLoaderLookup("hal.dll", "ExSetTimerResolution")'),
    ("KeSaveFloatingPointState bound for HAL.DLL", "return !halModule ? (PVOID)WkVxdKeSaveFloatingPointState : NULL;",
     "return (PVOID)WkVxdKeSaveFloatingPointState;", '!WkLoaderLookup("hal.dll", "KeSaveFloatingPointState")'),
)

BUILDS = {
    "vxd_fpu.c": (["qa/vmm_fpu_test.c"], "-Iqa/vmm_hio_host", "WK_FPU_SOURCE"),
    "vxd_timeres.c": (["qa/vmm_timeres_test.c"], "-Iqa/vmm_hio_host", "WK_TIMERES_SOURCE"),
    "vxd_sched.c": (["qa/vmm_sched_test.c", None, "host/hmathc.c", "qa/vmm_sched_model.c"],
                    "-Iqa/vmm_sched_host", None),
}


def read(path):
    with open(path, encoding="ascii", newline="") as stream:
        return stream.read().replace("\r\n", "\n")


def build_and_run(name, source, folder):
    sources, include, define = BUILDS[name]
    command = CC + [include]
    if define:
        command += ["-D%s=\"%s\"" % (define, source)]
        files = sources
    else:
        files = [source if item is None else item for item in sources]
    executable = str(Path(folder) / "altered")
    built = subprocess.run(command + files + ["-o", executable], cwd=SRC, capture_output=True)
    if built.returncode:
        return None
    ran = subprocess.run([executable], cwd=SRC, capture_output=True, timeout=60)
    return ran.returncode, ran.stdout.decode("ascii", "replace") + ran.stderr.decode("ascii", "replace")


def main():
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        for what, name, old, new, check in C_COPIES:
            text = read(SRC / "kernel" / name)
            if text.count(old) != 1:
                print("vmm_fpu_alter: %s: the text to alter is not there once" % what)
                failures += 1
                continue
            altered = Path(folder) / name
            altered.write_text(text.replace(old, new), encoding="ascii")
            result = build_and_run(name, str(altered), folder)
            if result is None:
                print("vmm_fpu_alter: %s: did not build" % what)
                failures += 1
            elif result[0] == 0 or check not in result[1]:
                print("vmm_fpu_alter: %s: %s" % (what, "passed" if result[0] == 0 else
                                                 "failed elsewhere: " + result[1].strip()[-300:]))
                failures += 1
        for what, name, old, new, check in GATE_COPIES:
            text = read(SRC / "kernel" / name)
            if text.count(old) != 1:
                print("vmm_fpu_alter: %s: the text to alter is not there once" % what)
                failures += 1
                continue
            vxd_fpgate_test.OVERRIDES.clear()
            vxd_fpgate_test.OVERRIDES[name] = text.replace(old, new)
            problems = vxd_fpgate_test.problems_found()
            vxd_fpgate_test.OVERRIDES.clear()
            if not any(check in problem for problem in problems):
                print("vmm_fpu_alter: %s: not caught (%s)" % (what, problems))
                failures += 1
        loader = SRC / "kernel/vxd_loader.c"
        text = open(loader, encoding="ascii", newline="").read()
        for what, old, new, check in LOADER_COPIES:
            if text.count(old) != 1:
                print("vmm_fpu_alter: %s: the text to alter is not there once" % what)
                failures += 1
                continue
            altered = Path(folder) / "vxd_loader.c"
            with open(altered, "w", encoding="ascii", newline="") as stream:
                stream.write(text.replace(old, new))
            try:
                vmm_95ke_test.selftest(altered, source_checks=False)
                print("vmm_fpu_alter: %s: passed" % what)
                failures += 1
            except subprocess.CalledProcessError as error:
                said = (error.stderr or b"").decode("ascii", "replace")
                if "-o" in error.cmd or check not in said:
                    print("vmm_fpu_alter: %s: %s" % (what, "did not build" if "-o" in error.cmd
                                                     else "failed elsewhere: " + said.strip()[-300:]))
                    failures += 1
    if failures:
        sys.exit(1)
    print("vmm_fpu_alter: %d altered copies, each caught by its named check" %
          (len(C_COPIES) + len(GATE_COPIES) + len(LOADER_COPIES)))


if __name__ == "__main__":
    main()
