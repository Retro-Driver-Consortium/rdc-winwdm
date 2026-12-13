#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""selftest: compile the Win32 sources of WKWDFX with Open Watcom's wcc386, the
compiler of the real build, when it can be found (the WATCOM environment
variable, tools/watcom, or wcc386 on the PATH). The host tests build the
portable parts with the host compiler only, which let an undeclared name in
wkwdfx_win.c through.
On Windows, also run the journal and file-hold checks in the scratch
directory. The registry call check also runs where Watcom is absent."""

import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(SRC, "installer"))
from kits import tools_kit  # noqa: E402

FILES = ("wkwdfx_win", "wkwdfx", "wkwdfx_core", "wkcab", "wkclaim", "wkclaim_win")


def registry_call_error(source, filename):
    api = "RegQueryInfoKeyA"
    helper_name = None
    if filename == "hostctl.c":
        api = "RegQueryInfoKeyA?"
        helper_name = "kmdfKeyInfo"
        if re.search(r'\bGetProcAddress\s*\([^;]*?,\s*"RegQueryInfoKeyA"\s*\)', source):
            return "RegQueryInfoKeyA lookup via GetProcAddress"
    elif filename == "wkclaim_win.c":
        helper_name = "own_key_info"

    call = re.compile(r"\b(" + api + r")\s*\(")
    if helper_name:
        helper = re.search(r"^static LONG " + helper_name + r"\([^\n]*\)\n\{\n.*?^\}",
                           source, re.M | re.S)
        if not helper or len(call.findall(helper[0])) != 1:
            return "expected one registry query call in " + helper_name
        source = source[:helper.start()] + source[helper.end():]
    raw = call.search(source)
    if raw:
        return "raw %s call" % raw[1]
    return None


def check_registry_calls():
    qa = Path(SRC, "qa")
    hostctl = qa / "hostctl.c"
    paths = [hostctl] + sorted((qa / "wkwdfx").rglob("*"))
    for path in paths:
        if path.suffix in (".c", ".h"):
            error = registry_call_error(path.read_text(encoding="ascii"), path.name)
            if error:
                print("check_wkwdfx_win_compile: %s in %s" % (error, path.name))
                return False

    source = hostctl.read_text(encoding="ascii")
    for statement, expected in (
        ("RegQueryInfoKey(key);", "raw RegQueryInfoKey call"),
        ("RegQueryInfoKeyA(key);", "raw RegQueryInfoKeyA call"),
        ('GetProcAddress(advapi,\n "RegQueryInfoKeyA");',
         "RegQueryInfoKeyA lookup via GetProcAddress"),
    ):
        mutation = source + "\nstatic void mutation(void)\n{\n    " + statement + "\n}\n"
        if registry_call_error(mutation, hostctl.name) != expected:
            print("check_wkwdfx_win_compile: HOSTCTL registry check missed " + expected)
            return False
    print("check_wkwdfx_win_compile: registry call checks passed")
    return True


def find():
    watcom = os.environ.get("WATCOM") or tools_kit(["watcom"], "h/stdio.h")
    if watcom:
        for sub in ("binl64", "binl", "binnt64", "binnt"):
            for name in ("wcc386", "wcc386.exe"):
                path = os.path.join(watcom, sub, name)
                if os.path.isfile(path):
                    return path, watcom
    path = shutil.which("wcc386")
    if path:
        return path, watcom or os.path.dirname(os.path.dirname(path))
    return None, None


def run_watcom(args, scratch, env):
    run = subprocess.run(args, cwd=scratch, env=env, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, universal_newlines=True,
                         creationflags=subprocess.CREATE_NO_WINDOW)
    if run.stdout:
        print(run.stdout, end="")
    return run.returncode


def win_file_selftest(compiler, scratch, env):
    env = dict(env, PATH=os.pathsep.join((os.path.dirname(compiler), env["PATH"])))
    for source in ("qa/wkclaim_win_test.c", "rt/rtsha256.c", "ndis/wkn6carrier.c"):
        code = run_watcom([compiler, "-zq", "-bt=nt", "-3r", "-wx", "-we",
                           "-i=" + os.path.join(SRC, "rt"), os.path.join(SRC, source)],
                          scratch, env)
        if code:
            return code
    exe = "wkclaim_win_test.exe"
    linker = os.path.join(os.path.dirname(compiler), "wlink.exe")
    with open(os.path.join(scratch, "wkclaim_win_test.lnk"), "w", encoding="ascii") as commands:
        commands.write("option quiet\nsystem nt\nname " + exe + "\n"
                       "file wkclaim_win_test.obj,wkclaim.obj,wkwdfx_core.obj,rtsha256.obj,wkn6carrier.obj\n"
                       "library advapi32\n")
    code = run_watcom([linker, "@wkclaim_win_test.lnk"], scratch, env)
    return code or run_watcom([os.path.join(scratch, exe), scratch], scratch, env)


def main(argv):
    if argv[1:] != ["selftest"]:
        print("usage: check_wkwdfx_win_compile.py selftest", file=sys.stderr)
        return 2
    if not check_registry_calls():
        return 1
    compiler, watcom = find()
    if not compiler:
        print("check_wkwdfx_win_compile: Open Watcom not found, skipped (the whole build compiles these files)")
        return 0
    env = dict(os.environ, WATCOM=watcom,
               INCLUDE=os.pathsep.join([os.path.join(watcom, "h", "nt"), os.path.join(watcom, "h")]))
    with tempfile.TemporaryDirectory() as scratch:
        for name in FILES:
            obj = os.path.join(scratch, name + ".obj")
            run = subprocess.run([compiler, "-zq", "-bt=nt", "-3r", "-zl", "-s", "-i=rt",
                                  "-wx", "-we", "-os", "-fo=" + obj,
                                  os.path.join("qa", "wkwdfx", name + ".c")],
                                 cwd=SRC, env=env, stdout=subprocess.PIPE,
                                 stderr=subprocess.STDOUT, universal_newlines=True,
                                 creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            if run.returncode:
                print(run.stdout)
                print("check_wkwdfx_win_compile: %s.c does not compile" % name)
                return 1
        print("check_wkwdfx_win_compile: %d WKWDFX sources compile with wcc386" % len(FILES))
        if os.name == "nt":
            return win_file_selftest(compiler, scratch, env)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
