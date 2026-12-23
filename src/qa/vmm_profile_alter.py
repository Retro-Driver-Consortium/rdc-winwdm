"""Altered copies of the hardware profile notification (kernel/vxd_pnp.c and
kernel/wdmnotify.c), each of which qa/vmm_pnplife_test.c must catch in the
case named (design record 0185, section 4.5).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
PNP, NOTIFY = "vxd_pnp.c", "wdmnotify.c"
LINK = ("    if (!profileOwned) {\n        profileOwned = TRUE;\n")
CASES = (
    ("the hook telling on the PnP thread", PNP,
     "    token = WkPlatDisable();\n    if (profileCount >= PROFILE_EVENTS - 1) {",
     "    if (WkSchedCurrentThread() == pnpThreadObject) { WkNotifyProfile(event, NULL); return 1; }\n"
     "    token = WkPlatDisable();\n    if (profileCount >= PROFILE_EVENTS - 1) {", "broadcasts from a routine"),
    ("events joined by kind", PNP, "    if (profileCount < PROFILE_EVENTS) {",
     "    for (token = 0; token < profileCount; ++token)\n"
     "        if (profileRing[(profileFirst + token) % PROFILE_EVENTS] == event) return 1;\n"
     "    token = WkPlatDisable();\n    if (profileCount < PROFILE_EVENTS) {", "each sequence of broadcasts"),
    ("a cancellation told with no query", NOTIFY, "event != WK_PROFILE_CHANGED && profileQuery)",
     "event != WK_PROFILE_CHANGED && (profileQuery || event == WK_PROFILE_CANCELLED))", "each sequence of broadcasts"),
    ("a second query leaving the first open", NOTIFY, "event != WK_PROFILE_CHANGED && profileQuery)",
     "event != WK_PROFILE_CHANGED && event != WK_PROFILE_QUERY && profileQuery)", "each sequence of broadcasts"),
    ("the platform not looked at", PNP, "|| !pnpThreadObject || !isWindows95()) return;", "|| !pnpThreadObject) return;",
     "when SHELL is hooked"),
    ("SHELL's version not looked at", PNP, "    if (version < 0x0400) {", "    if (0) {", "when SHELL is hooked"),
    ("no mark where events were lost", PNP, "        event = WK_PROFILE_LOST;", "        if (0) event = WK_PROFILE_LOST;",
     "more events than the ring has room for"),
    ("the request linked whenever the ring was empty", PNP, LINK,
     "    if (profileCount == 1) {\n        profileOwned = TRUE;\n", "broadcasts from a routine"),
    ("the end of a drain in two stretches", PNP,
     "        if (profileCount) linkRequest(&profileRequest);\n        else profileOwned = FALSE;\n",
     "        if (profileCount) linkRequest(&profileRequest);\n"
     "        else { WkPlatRestore(token); token = WkPlatDisable(); profileOwned = FALSE; }\n", "an event as a drain ends"),
    ("a drain with no bound", PNP, "    for (; left && !shutdownBegun; --left) {",
     "    for (; profileCount && !shutdownBegun; ) {", "broadcasts from a routine"),
    ("told on after the shutdown began", PNP, "    for (; left && !shutdownBegun; --left) {", "    for (; left; --left) {",
     "shutdown while a routine runs"),
    ("the static request given to the pool", PNP, "    if (request->Kind == REQUEST_PROFILE) return;", "    if (0) return;",
     "shutdown with the request linked"),
    ("the hook left in place", PNP, "    unhookProfiles();\n", "", "shutdown with the request linked"),
)
SOURCES = ("qa/vmm_sched_model.c", "kernel/vxd_cm95.c", "kernel/vxd_seh.c", "kernel/vxd_pnpid.c", "kernel/vxd_hio.c",
           "kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")


def selftest():
    cc = shlex.split(os.environ.get("CC", "cc"))
    flags = ["-DWK_HOST_TEST", "-Ikernel", "-Iinclude", "-Iqa/vmm_pnplife_host", "-std=c11", "-Wall", "-Wextra", "-O2"]
    with tempfile.TemporaryDirectory(prefix="vmm-profile-") as temporary:
        folder = Path(temporary)

        def compiled(source, name):
            target = folder / (name + ".o")
            subprocess.run([*cc, *flags, "-c", str(source), "-o", str(target)], cwd=SRC, check=True, timeout=300)
            return str(target)

        common = [compiled("qa/vmm_pnplife_test.c", "test")] + [compiled(s, Path(s).stem) for s in SOURCES]
        whole = dict((name, compiled("kernel/" + name, name)) for name in (PNP, NOTIFY))
        for name, file, before, after, case in CASES:
            text = (SRC / "kernel" / file).read_text(encoding="ascii")
            assert text.count(before) == 1, name
            # Compiled as if in kernel/, for the includes beside it.
            altered = folder / file
            altered.write_text(text.replace(before, after).replace('"../include/', '"').replace('"../host/', '"%s/' % (SRC / "host")),
                               encoding="ascii")
            objects = dict(whole)
            objects[file] = compiled(altered, "altered")
            target = folder / "vmm_pnplife_test"
            subprocess.run([*cc, *common, *objects.values(), "-o", str(target)], cwd=SRC, check=True, timeout=180)
            result = subprocess.run([str(target)], capture_output=True, text=True, timeout=120)
            want = "FAIL: the isolated case hardware profiles: " + case
            assert result.returncode and want in result.stdout, (name, result.stdout[-3000:])
    print("vmm_profile_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    selftest()
