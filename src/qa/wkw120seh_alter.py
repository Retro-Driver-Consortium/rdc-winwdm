"""Run WKW120's NTKERN policy and register wrappers against altered copies.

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
C_ALTERED = (
    ("install twice", "if (wkSehInstallAttempted) return;", "(void)wkSehInstallAttempted;",
     "lookups == 1 && driverHooks"),
    ("omit the missing-DDB report", '        WkW120Debug("WKW120: NTKERN control procedure unavailable\\r\\n");',
     "        (void)0;", 'lines == 1 && strstr(logText, "unavailable")'),
    ("overwrite a changed slot", "if (*slot != original)", "if (0)",
     "controlSlot == replacement && !WkW120SehOriginal"),
    ("wrap an unrelated handler", "    if (scope) {", "    if (scope || thread) {",
     "WkW120SehSelect(h8) == h8 && !WkW120SehTargets[0]"),
    ("ignore the registering thread", "scope && scope->Thread != thread", "scope && !thread",
     "WkW120SehSelect(h8) == h8 && !WkW120SehTargets[0]"),
    ("wrap a null handler", "if (!handler) return handler;", "if (!handler) handler = WkW120SehThunks[0];",
     "!WkW120SehSelect(NULL)"),
    ("allocate a new thunk for the same handler",
     "WkW120SehTargets[i] == handler || WkW120SehThunks[i] == handler",
     "WkW120SehThunks[i] == handler", "WkW120SehSelect(h8) == h0 && WkW120SehSelect(h8) == h0"),
    ("reuse a live slot on overflow", "    if (scope) {",
     "    if (scope) {\n        if (i == WK_SEH_SLOTS) i = 0;", "WkW120SehSelect(h16) == h16"),
    ("log every FS mismatch", "oldFs != newFs && !wkSehMismatchReported", "oldFs != newFs",
     'lines == 1 && strstr(logText, "FS 0030h; thread selector 0078h loaded")'),
    ("enable without checking saved IF", "(context->EFlags & (WK_SEH_IF | WK_SEH_VM)) == WK_SEH_IF",
     "!(context->EFlags & WK_SEH_VM)", "(liveFlags & 0x200U) == expectedIf"),
    ("leave IF masked at dispatch", "entryFlags = WkW120SehEnable();",
     "entryFlags = WK_SEH_IF;", "(liveFlags & 0x200U) == expectedIf"),
    ("test the software raise context", "#define WK_SEH_FAULT_CONTEXT 0x10017U",
     "#define WK_SEH_FAULT_CONTEXT 0x10007U", "(liveFlags & 0x200U) == expectedIf"),
    ("enable in protected user mode", "!(context->SegCs & 3U) && ", "",
     "(liveFlags & 0x200U) == expectedIf"),
    ("enable in V86 mode", "(context->EFlags & (WK_SEH_IF | WK_SEH_VM)) == WK_SEH_IF",
     "(context->EFlags & WK_SEH_IF)", "(liveFlags & 0x200U) == expectedIf"),
    ("enable in unwind", "!(((const unsigned *)record)[1] & WK_SEH_UNWIND)", "1",
     "(liveFlags & 0x200U) == expectedIf"),
    ("skip the native handler", "disposition = wkSehNative(record, frame, context, dispatcher);",
     "(void)frame; (void)dispatcher; disposition = 1;", "chainCalls == 1 && enabled == changes"),
    ("leave IF enabled on return to VMM", "if (!(entryFlags & WK_SEH_IF)) WkW120SehMask();",
     "(void)entryFlags;", "liveFlags == before"),
    ("publish twice", "if (wkSehHandlerAttempted) return;", "(void)wkSehHandlerAttempted;",
     "resolves == 1 && publications == 1 && published"),
    ("publish without a native handler", "if (!wkSehNative || WkW120PeldrAddExportTable",
     "if (WkW120PeldrAddExportTable", "wkSehNative == nativeHandler"),
    ("omit the publication failure report",
     'WkW120Debug("WKW120: native exception handler wrapper unavailable\\r\\n");',
     "(void)0;", "!published && lines == 1"),
)
ASM_ALTERED = (
    ("omit the FS load", "    int 20h\n    dd 00010199h", "    times 6 nop ; 00010199h", 12),
    ("omit the FS restore", "    pop fs\n%endmacro", "    lea esp, [esp+4]\n%endmacro", 13),
    ("lose the control return flags", "    add esp, 4\n    popad\n    popfd\n    ; Keep NTKERN's flags",
     "    add esp, 4\n    popad\n    lea esp, [esp+4]\n    ; Keep NTKERN's flags", 14),
    ("inspect the wrong registration argument", "    push dword [esp+44]",
     "    push dword [esp+40]", 15),
    ("copy the wrong callback arguments", "%rep 5\n    push dword [esp+36]",
     "%rep 5\n    push dword [esp+32]", 16),
    ("omit installation at Device_Init", "    call _WkW120SehInstall\n", "    times 5 nop\n", 18),
    ("omit handler publication at Device_Init", "    call _WkW120SehInstallHandler", "    times 5 nop", 18),
    ("omit SEH sti", "    pop eax\n    sti\n    ret\n",
     "    pop eax\n    nop\n    ret\n", 19),
)


def command(name, default):
    return shlex.split(os.environ.get(name, default))


def run(args, expected=0, diagnostic=""):
    result = subprocess.run(args, text=True, capture_output=True)
    if result.returncode != expected or diagnostic not in result.stderr:
        raise AssertionError(
            f"{shlex.join(map(str, args))}: expected exit {expected} {diagnostic!r}, "
            f"got exit {result.returncode}\n{result.stdout}{result.stderr}")


def changed(source, old, new):
    assert source.count(old) == 1, old
    return source.replace(old, new)


def selftest():
    c_source = (SRC / "kernel/wkw120vxd_seh.c").read_text(encoding="ascii")
    asm_source = (SRC / "kernel/wkw120vxd.asm").read_text(encoding="ascii")
    cc = command("CC", "cc")
    nasm = command("NASM", "nasm")
    ld = command("LD", "ld")
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        source = root / "altered.c"
        binary = root / "policy"
        compile_c = cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
                          "-I" + str(SRC / "kernel"), f'-DWK_SEH_SOURCE="{source}"',
                          SRC / "qa/wkw120seh_test.c", "-o", binary]
        for label, old, new, diagnostic in (("control", None, None, ""),) + C_ALTERED:
            source.write_text(changed(c_source, old, new) if old else c_source, encoding="ascii")
            try:
                run(compile_c)
                run([binary], int(old is not None), diagnostic)
            except AssertionError as error:
                raise AssertionError(label) from error

        harness = root / "harness.o"
        source = root / "altered.asm"
        obj = root / "altered.o"
        binary = root / "wrappers"
        run(nasm + ["-f", "elf32", SRC / "qa/wkw120seh_asm_test.asm", "-o", harness])
        for label, old, new, status in (("control", None, None, 0),) + ASM_ALTERED:
            code = changed(asm_source, old, new) if old else asm_source
            code = re.sub(r"(?m)^(\s*)int 20h(?=\n\s+dd )", r"\1call _test_vmm", code)
            code = code.replace("    sti\n", "    call _test_sti\n")
            source.write_text("extern _test_vmm, _test_sti\n" + code, encoding="ascii")
            try:
                run(nasm + ["-f", "elf32", source, "-o", obj])
                # VMM writes the original service pointers into the resident code.
                run(ld + ["-m", "elf_i386", "-N", "-o", binary, harness, obj])
                run([binary], status)
            except AssertionError as error:
                raise AssertionError(label) from error
    print(f"wkw120seh_alter: C and i386 assembly controls passed, "
          f"{len(C_ALTERED)} C and {len(ASM_ALTERED)} assembly alterations rejected")


if __name__ == "__main__":
    selftest()
