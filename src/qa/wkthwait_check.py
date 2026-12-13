"""Static check of the system-thread join probe WKTHWAIT.SYS (qa/wkthwait.c).

selftest: the source, its import list and the build group agree, and the
debug-port lines a rig reads are in the source, the legs in their order,
and the worker pool covers the full run. The provider probe built by the
same group imports every native target captured by the thread route.
compile: the source compiled for syntax by MSVC 6.0 under the flags of the
group wkthwait of installer/build_msvc.py, both images with every leg, and
WKTHWAIT.SYS with each waiting leg left out in turn, preprocessed as well to
see that exactly the legs of its mask print a BEGIN line (needs WK_MSVC6 and
WK_W2KDDK, so it is not part of make check)."""

# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

import contextlib
import io
import os
import re
import subprocess
import sys
from pathlib import Path
import tempfile
from unittest.mock import Mock, call, patch

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
NINE = ("PsCreateSystemThread", "PsTerminateSystemThread", "ObReferenceObjectByHandle",
        "ObfReferenceObject", "ObfDereferenceObject", "ZwClose", "KeWaitForSingleObject",
        "KeWaitForMultipleObjects", "ZwWaitForSingleObject")
# The legs in the order DriverEntry runs them, least risky first.
LEGS = ("legDump", "legBase", "legObject", "legTimeout", "legExited", "legMulti", "legHandle")
BEGINS = ("dump", "object", "object-no-timeout", "timeout", "exited", "multi", "handle")
# Every leg, then each waiting leg left out in turn: the timed object wait,
# timeout, exited, multi, handle and the object wait with no timeout.
VARIANTS = (0xff, 0xfb, 0xf7, 0xef, 0xdf, 0xbf, 0x7f)
# The bit of each leg that prints its own BEGIN line.
BITS = {"dump": 0x01, "object": 0x04, "object-no-timeout": 0x80, "timeout": 0x08, "exited": 0x10, "multi": 0x20,
        "handle": 0x40}
STRINGS = ('"WKTHWAIT "', '" BEGIN"', '" PASS"', '" FAIL"', '" SKIP "', '" status="', '"WKTHWAIT DONE"',
           '" failures="', '" stranded="', '"WKTHWAIT dump "', '"zw_wait_is_ke_wait"',
           '"create_status"', '"reference_status"', '"close_status"', '"done_status"', '"wait_status"',
           '"wait_running_status"', '"poll_running_status"', '"wait_exited_status"', '"poll_exited_status"',
           '"any_running_status"', '"all_running_status"', '"any_exited_status"', '"all_exited_status"',
           '"wait_running_stack"', '"wait_no_timeout_status"', '"object_is_worker_thread"',
           '"base"', '"base-vendor-access"', '"base-returns"')


def read(*parts):
    with open(os.path.join(SRC, *parts), encoding="ascii") as f:
        return f.read()


def imports():
    return re.findall(r"^WK_IMPORT\((\w+)\)$", read("qa", "wkthwait_imports.h"), re.M)


def check(condition, text):
    if not condition:
        raise SystemExit("wkthwait_check: " + text)


def selftest():
    source = read("qa", "wkthwait.c")
    names = imports()
    check(tuple(names[:9]) == NINE, "the nine names of record 0137 lead the import list, in order")
    check(len(set(names)) == len(names), "an import is listed twice")
    for name in names:
        check("CALL(%s," % name in source or "_imp__%s" % name in source, "import %s is not used" % name)
    for name in set(re.findall(r"\bCALL\((\w+),", source)) | set(re.findall(r"\b_imp__(\w+)\b", source)):
        check(name in names or name == "name", "%s is called but not listed" % name)
    for text in STRINGS:
        check(text in source, "debug string %s is missing" % text)
    for leg in BEGINS:
        check('begin("%s")' % leg in source, "leg %s prints no BEGIN line" % leg)
    entry = source[source.index("NTSTATUS NTAPI DriverEntry"):]
    at = [entry.index(leg + "();") for leg in LEGS]
    check(at == sorted(at), "the legs are not in their order")
    workers = re.search(r"static WORKER workers\[(\d+)\];", source)
    plan = re.search(r"\bplan\[\] = \{([^;]+)\};", source)
    starts = re.findall(r"= start\(([^,]+),", source)
    check(workers and plan and starts.count("plan[at].Leg") == 1,
          "could not count the worker pool and base plan")
    needed = len(starts) - 1 + plan[1].count("{")
    check(int(workers[1]) >= needed, "worker pool needs at least %d slots" % needed)
    # The isolated object-no-timeout build deliberately omits the timed wait.
    check(source.count(" w->Object, NULL);") == 1 and source.count("FALSE, NULL, &moved);") == 1,
          "unexpected number of waits with no timeout")
    check("#define WK_THWAIT_LEGS 0xff\n" in source, "the default image does not build every leg")
    check(source.count("#if WK_THWAIT_LEGS & LEG_OBJECT_NO_TIMEOUT\n") == 2,
          "bit 7 does not gate the object wait with no timeout on its own")
    # The no-timeout half opens after the timed half's block has closed.
    tail = source[:source.index('begin("object-no-timeout");')].rstrip()
    check(tail.endswith("#endif\n#endif\n\n#if WK_THWAIT_LEGS & LEG_OBJECT_NO_TIMEOUT"),
          "the object wait with no timeout is nested in the timed object block")
    for word in ("__try", "_except_handler3", "DbgPrint", "_allmul"):
        check(word not in source, "%s would add an import" % word)
    build = read("installer", "build_msvc.py")
    check("def group_wkthwait(self):" in build and build.count("'wkthwait'") >= 2,
          "build_msvc.py has no selectable group wkthwait")
    check("'WKTHWAIT'" in build and "'WKTHWAIN'" in build, "the group links both images")
    check_diagnostic_output()
    check_provider_probe()
    check_route_output()
    print("wkthwait_check: selftest passed (%d imports)" % len(names))


def check_diagnostic_output():
    sys.path.insert(0, os.path.join(SRC, "installer"))
    import build_msvc

    repo = os.path.dirname(SRC)
    with patch.object(build_msvc, "Build") as build, \
            patch.object(os.path, "isfile", return_value=True), \
            patch.object(build_msvc, "claim_thread_output"):
        for flags, groups in ((["--thread-wait-trace"], ["wkw120vxd"]),
                              (["--thread-wait-candidate"], ["w120", "wkw120vxd"])):
            command = ["--msvc", ".", "--w2kddk", ".", "--nt4ddk", ".", "--nasm", ".",
                       "--jwlink", ".", *flags, *groups, "--out"]
            for folder in (repo, os.path.join(SRC, "build"), os.path.join(SRC, "build", "W120"),
                           os.path.join(repo, "releases"), os.path.join(repo, "releases", "trace")):
                error = io.StringIO()
                with contextlib.redirect_stderr(error), contextlib.redirect_stdout(io.StringIO()):
                    try:
                        build_msvc.main(command + [folder])
                    except SystemExit as result:
                        check(result.code == 2 and "separate from release directories" in error.getvalue(),
                              "wrong rejection for %s in %s" % (flags[0], folder))
                    else:
                        check(False, "%s accepted release output %s" % (flags[0], folder))
                check(not build.called, "a rejected diagnostic selected the builder")
            with contextlib.redirect_stdout(io.StringIO()):
                check(build_msvc.main(command + [os.path.join(repo, "private-build")]) == 0,
                      "separate diagnostic output was refused")
            check(build.called, "separate diagnostic output did not reach the builder")
            build.reset_mock()


def check_provider_probe():
    import build_msvc

    source = read("kernel", "wkw120.c")
    prepare = source.split("unsigned NTAPI WkW120PrepareThreadGroup(", 1)[1].split("\n}", 1)[0]
    captured = re.findall(r'WkW120BootImport\((\d+),\s*"(\w+)"\)', prepare)
    kernel = [name for module, name in captured if module == "0"]
    hal = [name for module, name in captured if module == "1"]
    check(kernel and hal and len(kernel) + len(hal) == len(captured),
          "unexpected thread provider module")

    build = Mock(src=SRC)
    build.ddk.side_effect = lambda flags: flags
    build.cc.side_effect = lambda stem, source, flags: stem + ".obj"
    build.import_lib.side_effect = lambda stem, dll, names: stem + ".lib"
    with patch.dict(os.environ, {"WK_THWAIT_LEGS": "1", "WK_THWAIT_FORCE_ZW": "1"}):
        build_msvc.Build.group_wkthwait(build)
    check(build.cc.call_args_list[-1] == call("wkthprov", "qa/wkthprov.c", ["-Ikernel", "-Iqa"]),
          "wkthwait must compile the provider probe independently of wait-leg settings")
    check(build.import_lib.call_args_list[-2:] ==
          [call("wkthprov-ntoskrnl", "ntoskrnl.exe", kernel),
           call("wkthprov-hal", "hal.dll", hal)],
          "provider probe imports differ from WkW120PrepareThreadGroup")
    check(build.link.call_args_list[-1] == call("WKTHPROV.SYS", ["wkthprov.obj"],
          ["wkthprov-ntoskrnl.lib", "wkthprov-hal.lib"]),
          "wkthwait must link WKTHPROV.SYS with only the native import libraries")


def check_route_output():
    import build_msvc
    from build_msvc import route0150

    route = ["--thread-route-0150"]
    translate = ["--thread-route-ref-translate"]
    off = ["--no-thread-route-0150"]
    trace = ["--thread-wait-trace"]
    candidate = ["--thread-wait-candidate"]
    primary = ["w120", "wkw120vxd"]
    paired = [*primary, "wkn6r"]
    provider_define = ["WK_W120_THREAD_CANDIDATE"]
    route_define = ["WK_W120_THREAD_ROUTE_0150"]
    translated_defines = (provider_define, route_define + ["WK_ROUTE0150_REF_TRANSLATE=1"])

    with tempfile.TemporaryDirectory(dir=SRC) as repo, \
            patch.object(build_msvc, "Build") as build, \
            patch.object(os.path, "isfile", return_value=True), \
            contextlib.redirect_stdout(io.StringIO()):
        src = os.path.join(repo, "src")
        command = ["--src", src, "--msvc", ".", "--w2kddk", ".", "--nt4ddk", ".",
                   "--nasm", ".", "--jwlink", ".", "--watcom", "."]
        route_out = ["--out", os.path.join(repo, "route")]
        translated_out = ["--out", os.path.join(repo, "translated")]
        candidate_out = ["--out", os.path.join(repo, "candidate")]

        def write_image(group):
            args = build.call_args.args[0]
            if group == "wkn6r" and os.environ.get("WKN6R_TRACE") == "1":
                name = "N51T/WKN6R.SYS"
            else:
                name = dict(zip(("w120", "wkw120vxd", "wkn6r"), route0150.IMAGES))[group]
            image = Path(args.out) / name
            image.parent.mkdir(parents=True, exist_ok=True)
            image.write_bytes(name.encode("ascii"))

        for group in ("w120", "wkw120vxd", "wkn6r", "ndis51vxd"):
            method = getattr(build.return_value, "group_" + group)
            method.side_effect = lambda group=group: write_image("wkn6r" if group == "ndis51vxd" else group)

        def accept(argv, defines, fixture=False):
            build.reset_mock()
            check(build_msvc.main(command + argv) == 0 and build.call_count == 1,
                  "valid thread build did not reach the builder")
            args = build.call_args.args[0]
            check(build_msvc.thread_build_defines(args) == defines, "wrong thread build defines")
            check(build.return_value.thread_wait_candidate_probe.called == fixture,
                  "wrong diagnostic fixture selection")
            return args

        def reject(argv, reason):
            build.reset_mock()
            error = io.StringIO()
            with contextlib.redirect_stderr(error):
                try:
                    build_msvc.main(command + argv)
                except SystemExit as result:
                    check(result.code == 2 and reason in error.getvalue(),
                          "wrong route rejection for %s" % argv)
                else:
                    check(False, "accepted invalid route arguments %s" % argv)
            check(not build.called, "a rejected route build selected the builder")

        default = (provider_define, route_define)
        args = accept([], default)
        check(args.out == os.path.join(src, "build") and "ndis51vxd" in args.groups,
              "the whole route build must use the normal release layout and include WKN6R")
        check(set(route0150.release_images(args.out)) == set(route0150.IMAGES),
              "the whole build did not record the three release inputs")
        for group in paired + ["ndis51vxd"]:
            accept([group], default)
            reject(off + [group], "requires a separate --out")
        check(set(route0150.release_images(args.out)) == set(route0150.IMAGES),
              "partial rebuild lost a release input")

        split = ["--out", os.path.join(repo, "split")]
        accept(split + primary, default)
        accept(split + ["wkn6r"], default)
        reject(off + split + paired, "mode differs")
        reject(trace + split + ["wkw120vxd"], "mode differs")
        accept(trace + ["--out", os.path.join(repo, "trace"), "wkw120vxd"], ([], []))
        trace_stub = Path(repo) / "trace-stub"
        with patch.dict(os.environ, {"WKN6R_TRACE": "1"}):
            accept(["--out", str(trace_stub), *paired], default)
        check(route0150.receipt(trace_stub / "N51T/WKN6R.SYS").is_file() and
              not (trace_stub / route0150.IMAGES[2]).exists(),
              "a traced stub was recorded as a release input")
        disabled = ["--out", os.path.join(repo, "off")]
        accept(off + disabled + paired, ([], []))
        reject(disabled + ["wkw120vxd"], "mode differs")
        old = Path(repo) / "old"
        (old / "N51").mkdir(parents=True)
        (old / route0150.IMAGES[2]).write_bytes(b"old stub")
        reject(["--out", str(old), "wkw120vxd"], "unclaimed thread images")
        (old / route0150.CLAIM).write_text("route\n", encoding="ascii")
        reject(["--out", str(old), "wkw120vxd"], "lacks a matching route 0150 build receipt")
        accept(["--out", str(old), *paired], default)
        (old / route0150.BUILDING).touch()
        reject(["--out", str(old), "wkw120vxd"], "another thread provider build")
        (old / route0150.BUILDING).unlink()

        with patch.object(build.return_value, "group_wkw120vxd", side_effect=RuntimeError):
            try:
                build_msvc.main(command + ["--out", str(old), "wkw120vxd"])
            except RuntimeError:
                pass
            else:
                check(False, "failed compile did not propagate")
        check(not (old / route0150.BUILDING).exists(), "failed build left the output locked")
        check(not route0150.receipt(old / "WKW120.VXD").exists(), "failed build left a current receipt")
        reject(["--out", str(old), "w120"], "lacks a matching route 0150 build receipt")
        accept(["--out", str(old), "wkw120vxd"], default)
        release = ["--out", os.path.join(repo, "releases", "kit")]
        accept(route + release + paired, (provider_define, route_define))
        accept(candidate + candidate_out + primary, (provider_define, []), fixture=True)
        accept(route_out + paired, default)
        accept(route + route_out + primary + ["ndis51vxd"], (provider_define, route_define))
        args = accept(route + translate + translated_out + paired, translated_defines)
        with open(os.path.join(args.out, ".thread-provider-build"), encoding="ascii") as marker:
            check(marker.read() == "route ref-translate=1\n", "translated route claim missing")
        accept(route + translate + translated_out + paired, translated_defines)
        reject(route + translated_out + paired, "same reference-mask choice")
        reject(route + translate + route_out + paired, "same reference-mask choice")
        reject(translate + paired, "requires --thread-route-0150")
        reject(translate + candidate + candidate_out + primary, "requires --thread-route-0150")
        reject(route + translate + candidate + candidate_out + paired, "cannot be combined")
        reject(route + translate + candidate_out + paired, "separate from candidate output")
        reject(route + candidate_out + paired, "separate from candidate output")
        reject(candidate + route_out + primary, "separate from candidate output")
        legacy = os.path.join(repo, "legacy-candidate")
        os.mkdir(legacy)
        with open(os.path.join(legacy, "WKTHCAND.SYS"), "wb"):
            pass
        reject(route + ["--out", legacy] + paired, "separate from candidate output")
        reject(route + candidate + route_out + paired, "cannot be combined")
        reject(route + ["--thread-wait-trace"] + route_out + paired, "cannot be combined")
        for missing in paired:
            reject(route + [group for group in paired if group != missing], "requires w120")


def compile_check():
    sys.path.insert(0, os.path.join(SRC, "installer"))
    import build_msvc
    from kits import tools_kit
    msvc = os.environ.get("WK_MSVC6") or tools_kit(["MSVC600", "msvc6"], "VC98/BIN/CL.EXE")
    ddk = os.environ.get("WK_W2KDDK") or tools_kit(["ntddk"], "inc/ddk/ntddk.h")
    check(msvc and ddk, "compile needs WK_MSVC6 and WK_W2KDDK")
    env = dict(os.environ, PATH=os.pathsep.join([os.path.join(msvc, "VC98", "BIN"),
               os.path.join(msvc, "COMMON", "MSDEV98", "BIN"), os.environ.get("PATH", "")]))
    include = ["-I" + os.path.join(SRC, "include"), "-I" + os.path.join(SRC, "kernel", "msvc"),
               "-I" + os.path.join(ddk, "inc", "ddk"), "-I" + os.path.join(ddk, "inc"),
               "-I" + os.path.join(msvc, "VC98", "INCLUDE"), "-Ikernel", "-Iqa"]
    for extra in [[]] + [["-DWK_THWAIT_LEGS=0x%x" % legs] for legs in VARIANTS[1:]] + [["-DWK_THWAIT_NO_ZW"]]:
        command = [os.path.join(msvc, "VC98", "BIN", "CL.EXE")] + build_msvc.BASE_FLAGS + ["-Zs"] + include + extra + ["qa/wkthwait.c"]
        done = subprocess.run(command, cwd=SRC, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        check(done.returncode == 0, "MSVC refused the source %s:\n%s" % (extra, done.stdout.decode("ascii", "replace")))
    for legs in VARIANTS:
        command = ([os.path.join(msvc, "VC98", "BIN", "CL.EXE")] + build_msvc.BASE_FLAGS + ["-EP"] + include +
                   ["-DWK_THWAIT_LEGS=0x%x" % legs, "qa/wkthwait.c"])
        done = subprocess.run(command, cwd=SRC, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        check(done.returncode == 0, "MSVC could not preprocess legs 0x%x" % legs)
        text = done.stdout.decode("ascii", "replace")
        for leg, bit in BITS.items():
            check(('begin("%s")' % leg in text) == bool(legs & bit),
                  "legs 0x%x: leg %s is %s" % (legs, leg, "missing" if legs & bit else "built"))
    print("wkthwait_check: compile passed")


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        selftest()
    elif sys.argv[1:] == ["compile"]:
        compile_check()
    else:
        raise SystemExit("usage: wkthwait_check.py selftest|compile")
