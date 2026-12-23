"""Altered copies of the driver host's raise (kernel/wkseh.asm's
WkHostRaiseException and kernel/wkseh_disp.c), each of which qa/sehw32.c must
catch in the check named, or, for the one of SHARED, by the program's end
(design record 0185, section 3.4). It runs programs of the build host's, so it is run there by hand and not by make check:

    python qa/sehw32_alter.py --msvc DIR --w2kddk DIR --nasm nasm.exe

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import contextlib
import io
import os
from pathlib import Path
import shutil
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
import build_msvc  # noqa: E402

FILES = ("qa/sehw32.c", "kernel/wkseh.c", "kernel/wkseh.h", "kernel/wkseh.asm", "kernel/wkseh_disp.c",
         "kernel/wkseh_disp.h", "kernel/wdxp9x.h")
RESTORE = "    pop edx\n    pop ecx\n    pop eax\n    popfd\n    jmp _WkRtlRaiseException@4\n"
CASES = (
    ("the caller's EDX lost", "kernel/wkseh.asm", RESTORE, RESTORE.replace("    pop edx\n", "    add esp, byte 4\n"),
     "the context has the caller's registers"),
    ("the caller's flags lost", "kernel/wkseh.asm", RESTORE, RESTORE.replace("    popfd\n", "    lea esp, [esp+4]\n    test esp, esp\n"),
     "and the caller's flags"),
    ("the level not asked for", "kernel/wkseh.asm", "    cmp al, 2\n    jae .fallback\n", "", "DISPATCH_LEVEL falls back"),
    ("the room not looked at", "kernel/wkseh.asm", "    add eax, HOST_ROOM\n    jc .fallback\n", "", "no handler took"),
    ("a frame made before the checks", "kernel/wkseh.asm", "_WkHostRaiseException@4:\n    pushfd\n",
     "_WkHostRaiseException@4:\n    pushfd\n    mov [esp-64], eax\n", "nothing written past the four words"),
    ("a routine between the driver and the entry", "kernel/wkseh.asm", RESTORE,
     RESTORE.replace("    jmp _Wk", "    push dword [esp+4]\n    call _Wk") + "    ret 4\n", "the address is the caller's call site"),
    ("the unwind answered as a nested raise", "kernel/wkseh_disp.c",
     "    if (((WK_SEH_RECORD *)record)->Flags & WK_SEH_UNWIND_FLAGS) return WK_SEH_CONTINUE_SEARCH;\n    *(void **)dispatcher = "
     "((WK_SEH_WRAP *)frame)->Establisher;\n    return WK_SEH_NESTED;",
     "    record = record;\n    *(void **)dispatcher = ((WK_SEH_WRAP *)frame)->Establisher;\n    return WK_SEH_NESTED;", None),
    ("the dispatcher's own raises past the entry's checks", "kernel/wkseh_disp.c", "#define WK_SEH_RAISE_AGAIN WkHostRaiseException",
     "#define WK_SEH_RAISE_AGAIN WkRtlRaiseException", "too little room left, the status alone"),
)
SHARED = "the unwind answered as a nested raise"
SHARED_AFTER = "sehw32: the same with this repository's RtlRaiseException and RtlUnwind"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("--msvc", "--w2kddk", "--nasm"):
        parser.add_argument(name, required=True)
    given = parser.parse_args()
    for name, file, before, after, diagnostic in (("as it is", None, "", "", None),) + CASES:
        # A program that has just died can still hold its file for a moment.
        with tempfile.TemporaryDirectory(prefix="sehw32-", ignore_cleanup_errors=True) as temporary:
            root = Path(temporary) / "src"
            for source in FILES:
                (root / source).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy(SRC / source, root / source)
            if file:
                text = (root / file).read_text(encoding="ascii")
                assert text.count(before) == 1, name
                (root / file).write_text(text.replace(before, after), encoding="ascii")
            args = argparse.Namespace(src=str(root), out=str(Path(temporary) / "out"), nt4ddk=None, jwlink=None, watcom=None,
                                      keep_going=False, stream_lock_trace=False, avstream_flags=[], avstream_trace=False,
                                      thread_wait_trace=False, thread_wait_candidate=False, thread_route_0150=False,
                                      no_thread_route_0150=True, thread_route_ref_translate=False, avstream_qualification=False,
                                      **vars(given))
            said = io.StringIO()
            failed = None
            with contextlib.redirect_stdout(said):
                try:
                    build_msvc.Build(args).sehw32()
                except SystemExit as end:
                    failed = next((name for name in ("sehw32", "sehhost") if name + "-run" in str(end)), str(end))
            logs = [Path(args.out, "msvc-logs", name + "-run.log") for name in ("sehw32", "sehhost")]
            output = "".join(log.read_text(encoding="ascii", errors="replace") for log in logs if log.is_file()) or said.getvalue()
            if not file:
                assert not failed and output.count(" 0 failed") == 2, output
                print("\n".join(line for line in output.splitlines() if line.endswith(" failed")))
                continue
            lines = [line for line in output.splitlines() if line.startswith("FAIL")]
            # The host's raise is only in sehhost.exe, which runs after
            # sehw32.exe: that one must have passed, so that its end is not
            # taken for the altered copy's. The one copy of what both
            # programs have ends the first, before it can name a check; every
            # other must fail in the check named.
            first = logs[0].read_text(encoding="ascii", errors="replace") if logs[0].is_file() else ""
            program = "sehw32" if name == SHARED else "sehhost"
            assert failed == program and (program == "sehw32" or " 0 failed" in first), (name, failed, output)
            if program == "sehw32":
                # It ends where the raise of the dispatcher's own unwind begins.
                last = [line for line in first.splitlines() if line.strip()][-1]
                assert not lines and last.startswith(SHARED_AFTER), (name, output)
            else:
                assert any(diagnostic in line for line in lines), (name, output)
            print("caught: %s (%s)" % (name, lines[0] if lines else program + ".exe ended"))
    print("sehw32_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    main()
