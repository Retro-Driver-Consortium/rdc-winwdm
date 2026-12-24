# HOSTCTL's [Drivers32] commands and the automatic registration (design record
# 0181, section 15): hostctl_winmm_test.c over the functions of hostctl.c,
# then the same with one fault planted at a time. Each altered copy must
# build and fail the check named for it.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CODE, LIB = "hostctl_winmm_under_test.h", "hostctl_lib.h"

ALTERATIONS = (
    # (what is wrong, the file, the text there, the faulty text, the check that must fail)
    ("any driver without a device replaced", LIB, "(hcSame(value, \"mmdrv.dll\") && !outs && !ins)", "(!outs && !ins)", "another driver is left"),
    ("only outputs counted", LIB, "&& !outs && !ins)", "&& !outs && ins + 2)", "one input is a device"),
    ("only inputs counted", LIB, "&& !outs && !ins)", "&& outs + 2 && !ins)", "one output is a device"),
    ("an unread count taken for none", CODE, "ask ? (int)ask() : -1;", "ask ? (int)ask() : 0;", "a count not read"),
    ("the counts asked after the wave entry is changed", CODE, "        winmmLook();\n        result = HcWinmmRegister(&winmmOps);\n",
     "        winmmLook();\n        result = HcWinmmRegister(&winmmOps);\n        winmmDevices(\"midiOutGetNumDevs\");\n", "counts come first"),
    ("the old value not kept", CODE, "\"wdmwave.prev\", value[0] ? value : NULL,", "\"wdmwave.prev\", NULL,", "wave put back"),
    ("MIDI not taken", CODE, "return midiEntries(remove, winmmTakeMidi ? winmmMidi : NULL);", "return midiEntries(remove, NULL);", "both entries taken"),
    ("a user's MIDI command takes the entry", CODE, "result = midiEntries(remove, NULL);", "result = midiEntries(remove, \"mmdrv.dll\");", "midi install leaves it"),
    ("later systems lose an entry", CODE, "    if ((GetVersion() & 0xffff) != 0x0a03) return;\n", "", "NT 4.0 asks nothing"),
    ("an entry changed since put back", CODE, "        if (i < 10 && stricmp(now, \"wdmwave.dll\")) i = 10;\n", "", "changed during the removal"),
    ("wave taken without the probed value", CODE, "if (taken && stricmp(value, taken)) return WAVE_LEFT;", "", "wave changed after the counts"),
    ("wave written without a second look", CODE, "sizeof(now)) || stricmp(now, value)) {", "sizeof(now))) {", "wave changed before the write"),
    ("MIDI taken without the probed value", LIB, "taken && hcSame(old, taken) &&", "taken &&", "midi changed after the counts"),
    ("a slot written without a second look", LIB, "if (!hcSame(backup, old)) result = HC_MIDI_FULL;\n            else if", "if", "midi changed before the write"),
    ("a slot put back by an earlier look", LIB, "        if (!p->read(c, prevKey, backup, sizeof(backup))) return HC_MIDI_FAILED;\n        old[0] = 0;\n"
     "        if (i < 10 && !p->read(c, slots[i], old, sizeof(old))) return HC_MIDI_FAILED;\n",
     "        old[0] = 0;\n        if (i < 10 && !p->read(c, slots[i], old, sizeof(old))) return HC_MIDI_FAILED;\n"
     "        if (!p->read(c, prevKey, backup, sizeof(backup))) return HC_MIDI_FAILED;\n", "changed during the removal"),
    ("an earlier Windows' driver put back", CODE, "            WritePrivateProfileString(\"Drivers32\", \"wdmwave.prev\", NULL, \"system.ini\");\n        }\n", "        }\n",
     "an earlier Windows' driver does not come back"),
    ("a refresh takes any driver's entry", CODE, "winmmTakeWave ? winmmWave : \"\"", "winmmTakeWave ? winmmWave : NULL",
     "a refresh takes no new driver's entry"),
    ("host unregister keeps the entries", CODE, "return !winmmRemove(); }", "return 1; }", "host unregister puts both back"),
    ("take not saved", CODE, "        if (winmmForce && result == HC_WINMM_OK", "        if (0 && result == HC_WINMM_OK", "take saves when nothing changes"),
    ("take from a driver nobody was asked about", CODE, " && !stricmp(winmmWave, winmmWanted)", "", "take leaves a driver nobody was asked about"),
    ("an unread old value taken for none", CODE, "        if (!midiProfileRead(NULL, \"wdmwave.prev\", value, sizeof(value))) return", "        if (!midiProfileRead(NULL, \"wdmwave.prev\", value, sizeof(value)) && 0) return", "an old value not read keeps the entry"),
)


def between(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at)]


def main():
    source = (SRC / "qa/hostctl.c").read_text(encoding="ascii")
    code = (between(source, "static int mixerPlace(", "/* The system's WDMWAVE.DLL.") +
            between(source, "/* Under lockDrivers32, which other programs", "/* HOSTCTL winmm auto,") +
            between(source, "/* HOSTCTL winmm remove, for Uninstall", "#include \"hostctl_record.h\""))
    files = {CODE: code}
    for name in (LIB, "hostctl_midi_profile.h", "hostctl_winmm_test.c"):
        files[name] = (SRC / "qa" / name).read_text(encoding="ascii")
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as folder:
        folder = Path(folder)
        exe = folder / "test"

        def run(altered):
            for name, text in altered.items():
                (folder / name).write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-Wno-unused-function", "-Wno-format-overflow",
                                 "-I", str(SRC / "include"), "-I", str(SRC / "qa"), str(folder / "hostctl_winmm_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)

        result = run(files)
        print(result.stdout, end="")
        if result.returncode:
            print("hostctl_winmm_test: exit %d" % result.returncode)
            return 1
        missed = 0
        for what, name, old, new, expected in ALTERATIONS:
            assert files[name].count(old) == 1, (what, files[name].count(old))
            result = run(dict(files, **{name: files[name].replace(old, new)}))
            if result.returncode != 1 or "FAIL %s (line" % expected not in result.stdout:
                missed += 1
                print("NOT CAUGHT: %s: exit %d, wanted '%s'\n%s" % (what, result.returncode, expected, result.stdout))
        print("hostctl_winmm_test: %d of %d altered copies caught" % (len(ALTERATIONS) - missed, len(ALTERATIONS)))
        return missed != 0


if __name__ == "__main__":
    sys.exit(main())
