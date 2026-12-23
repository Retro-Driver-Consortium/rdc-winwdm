# HOSTCTL's no-clobber markers (design record 0188, sections 3.2 to 3.4):
# hostctl_template_test.c over the registry adapter, installHeld and
# removeDriver of hostctl.c, then the same with one fault planted at a time.
# Each altered copy must build and fail the check named for it.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALL = "hostctl_install_under_test.h"
COPIED = ("hostctl_inf.h", "hostctl_noclobber.h", "hostctl_consumer.h", "hostctl_remove.h", "hostctl_template_test.c")

INF, MARKS, RULE = "hostctl_inf.h", "hostctl_noclobber.h", "hostctl_consumer.h"
PHASE_A = "            infVisit(&x, &w);\n            infMarkModel(&x);\n"
ALTERATIONS = (
    # (what is wrong, the file, the text there, the faulty text, the check that must fail)
    ("the no-clobber bit not read", MARKS, "return (flags & INF_FLAG_NOCLOBBER) && !(flags & INF_FLAG_DELVAL);",
     "(void)flags; return 0;", "no-clobber marker written"),
    ("sections in the file's order", MARKS, "    l->at = -1;\n",
     "    l->at = -1;\n    if (l->count == 2 && infSection(doc, l->names[0]) > infSection(doc, l->names[1])) {\n"
     "        char swap[INF_NAME];\n        strcpy(swap, l->names[0]); strcpy(l->names[0], l->names[1]); strcpy(l->names[1], swap);\n    }\n",
     "directive order decides"),
    ("a question mark accepted", MARKS, " || *name == '?') return 0;", ") return 0;", "question mark imported plain"),
    ("every line written", INF, "        if (part < INF_PARTS && !infEffective(x, part, &l)) continue;\n", "",
     "no intermediate value seeded"),
    ("the enumerated name trusted", MARKS, "    if (!infPlainAscii(name)) return INF_OUTSIDE;\n",
     "    if (!infPlainAscii(name)) return INF_OUTSIDE;\n    if (key) return INF_IN_SET;\n", "look-alike marker left",
     # It is not removed by the name it shows either: past it, or the sweep has no end.
     "if (infFailures(ops) == before) { infMarkerGone(&seen, index); continue; }",
     "if (infFailures(ops) == before) { ++index; continue; }"),
    ("lines keyed by the INF's ID", MARKS,
     "int x = *a == '\\\\' ? '#' : infFold((unsigned char)*a), y = *b == '\\\\' ? '#' : infFold((unsigned char)*b);",
     "int x = infFold((unsigned char)*a), y = infFold((unsigned char)*b);", "mapped IDs share lines"),
    ("a required marker removed after a failure", MARKS, "if (last.visit < 0 || !infMarks(last.flags)) {",
     "if (s->told || last.visit < 0 || !infMarks(last.flags)) {", "partial sweep keeps required"),
    ("the first line taken", MARKS,
     "        for (i = t->count - 1; i >= 0; --i) {\n", "        for (i = 0; i < t->count; ++i) {\n", "plain then marked ends marked"),
    ("a marker removed with the values", INF, "        if (part < INF_PARTS && !infEffective(x, part, &l)) continue;\n",
     "        if (part < INF_PARTS && ops->markers && !infMarks(flags) && !f[1][0]) {\n"
     "            void *id = ops->markers->open(ops->context, NULL, x->held->idPath);\n"
     "            void *marks = id ? ops->markers->open(ops->context, id, infPartMarkers[part]) : NULL;\n"
     "            if (marks) { ops->remove(ops->context, marks, f[2]); ops->close(ops->context, marks); }\n"
     "            if (id) ops->close(ops->context, id);\n        }\n"
     "        if (part < INF_PARTS && !infEffective(x, part, &l)) continue;\n", "G2 value never overwritten"),
    ("the values written after a failed marker", INF, "run the install again\", failed);\n        infTell(ops);\n        goto done;\n"
     "    }\n\n    for (i = 0, x.visit = 0; i < held->count; ++i) {",
     "run the install again\", failed);\n        infTell(ops);\n"
     "    }\n\n    for (i = 0, x.visit = 0; i < held->count; ++i) {", "failed marker write changes nothing"),
    ("the sweep run after a failed value", INF, "        infTell(ops);\n        goto done;\n    }\n\n    for (i = 0, x.visit = 0; ops->markers",
     "        infTell(ops);\n    }\n\n    for (i = 0, x.visit = 0; ops->markers", "failure suppresses sweep"),
    ("the sweep run for each INF", MARKS, "        if (infSameId(f[m->field], x->id)) return at;\n",
     "        if (*doc == x->doc && infSameId(f[m->field], x->id)) return at;\n", "two INFs keep both markers"),
    ("ambiguous names passed over", MARKS, "return s.ambiguous || s.unread ||", "return s.unread ||",
     "ambiguous names fail the install"),
    ("one of two ambiguous names removed", MARKS, "        if (kind == INF_IN_SET) {\n            INFLAST last;\n",
     "        if (kind == INF_IN_SET || kind == INF_AMBIGUOUS) {\n            INFLAST last;\n",
     "ambiguous names are left"),
    ("the rule reads the INFs", RULE, "        else s->plain = 1;\n", "        else if (infNames(s->name)) s->plain = 1;\n",
     "omitted value is not kept"),
    ("names compared with their case", MARKS, "return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;", "return c;",
     "case-folded names are one"),
    ("a marker for a name past ASCII", MARKS, "if (*name < 0x20 || *name > 0x7e || *name == '?') return 0;",
     "if (*name == '?') return 0;", "non-ASCII no-clobber imported plain"),
    ("the value before its marker", INF, PHASE_A,
     "            infVisit(&x, &w);\n            importId(&x);\n            infMarkModel(&x);\n", "first-time marker precedes value"),
    ("an absent value's removal a failure", INSTALL, "    if (result != ERROR_FILE_NOT_FOUND) infRegFailed(context, result);  /*",
     "    infRegFailed(context, result);  /*", "retry converges"),
    ("the mutex taken after the first change", INSTALL, "    HANDLE mutex = templatesLock(\"install\");\n",
     "    HANDLE mutex = HcHostInstall(&hostOps, \"\", \"\") ? templatesLock(\"install\") : NULL;\n", "timeout changes nothing"),
    ("a failed reading passed over by the rule", RULE, "if (s.unread || s.plain || !s.marked || ops->failures(ops->context) != before)",
     "(void)before;\n    if (s.plain || !s.marked)", "incomplete scan is not known"),
    ("no mutex taken", INSTALL, "    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) return mutex;\n",
     "    if (wait != WAIT_FAILED) return mutex;\n", "second install waits"),
    ("the rule reads the stack's drivers alone", RULE, "        hcSettingDriver(&s, key);\n",
     "        if (inStack(driver)) hcSettingDriver(&s, key);\n", "unattached filter template overwrites"),
    ("the rule compares within a part", RULE, "{ \"\", \"Device Parameters\" }", "{ \"\", \"\" }",
     "hardware part overwrites driver part"),
    ("a path of two-byte characters made normal", MARKS, "    for (; *in; ++in) if (*in & 0x80) return;\n", "", "a character's second byte is no separator"),
    ("the written path not made normal", MARKS, "    if (fields > 1) infPathNormal(f[1]);\n", "", "one path for every spelling"),
    ("the rule takes a setting outside ASCII", RULE, " || !infPlainAscii(subkey) || !infPlainAscii(name)) return", ") return",
     "a setting outside ASCII is not known",
     # A template's value of that name would answer for it.
     "if (!infPlainAscii(name)) { s->unread = 1; continue; }", ""),
    ("the rule passes over a stored value outside ASCII", RULE, "if (!infPlainAscii(name)) { s->unread = 1; continue; }",
     "if (!infPlainAscii(name)) continue;", "a stored value outside ASCII is not known"),
    ("the rule passes over a stored subkey outside ASCII", RULE, "        if (!infPlainAscii(name) && hcSettingAbove(",
     "        if (0 && hcSettingAbove(", "a stored subkey outside ASCII is not known"),
    ("a driver of any class connected", INSTALL, " && !infIcmp(value, \"Media\")) return 1;", ") return 1;", "another class is not connected"),
    ("the last driver's connection left", INSTALL, "!winmmMarked() && !winmmRelease()", "0 && !winmmMarked()",
     "the last one takes the connection back"),
    ("the first driver's removal takes the connection", INSTALL, "!winmmMarked() && !winmmRelease()", "!winmmRelease()",
     "one is still there"),
    ("install silent about no connection", INSTALL, "if (sound) return winmmRegister();", "if (sound) winmmRegister();",
     "install tells of no connection"),
    ("/nowinmm leaves the connection", INSTALL, "    winmmUnused();\n    return 0;", "    return 0;",
     "/nowinmm connects nothing and takes back"),
    ("the rule promises a first write", RULE, "return present ? HC_SETTING_KEPT : HC_SETTING_NOT_KNOWN;",
     "(void)present;\n    return HC_SETTING_KEPT;", "absent value is not known"),
)


def between(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at)]


def main():
    source = (SRC / "qa/hostctl.c").read_text(encoding="ascii")
    install = (between(source, "/* Registry adapter for the INF reader.", "/* The file operations of hostctl_lib.h") +
               between(source, "/* The writers of the hosted drivers' INF settings", "/* HOSTCTL host register:") +
               between(source, "#include \"hostctl_remove.h\"", "static HANDLE openHost("))
    files = dict((name, (SRC / "qa" / name).read_text(encoding="ascii")) for name in COPIED)
    files["hostctl_template_test.c"] = files["hostctl_template_test.c"].replace(
        '"../host/hpure.h"', '"%s"' % (SRC / "host/hpure.h").as_posix())
    files[INSTALL] = install
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as folder:
        folder = Path(folder)
        exe = folder / "test"

        def run(altered, *flags):
            for name, text in altered.items():
                (folder / name).write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-Wno-unused-function", "-Wno-format-overflow",
                                 *flags, str(folder / "hostctl_template_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, encoding="latin-1", timeout=120)

        # Again with no room for the tables, so that the INFs are read through.
        for flags in ((), ("-DINF_MODELS=1", "-DINF_LINES=1")):
            result = run(files, *flags)
            print(result.stdout, end="")
            if result.returncode:
                return 1
        missed = 0
        for what, name, old, new, expected, *more in ALTERATIONS:
            text = files[name]
            for old, new in zip([old] + more[::2], [new] + more[1::2]):
                assert text.count(old) == 1, (what, text.count(old))
                text = text.replace(old, new)
            result = run(dict(files, **{name: text}))
            if result.returncode != 1 or "FAIL %s (line" % expected not in result.stdout:
                missed += 1
                print("NOT CAUGHT: %s: exit %d, wanted '%s'\n%s" % (what, result.returncode, expected, result.stdout))
        print("hostctl_template_test: %d of %d altered copies caught" % (len(ALTERATIONS) - missed, len(ALTERATIONS)))
        return missed != 0


if __name__ == "__main__":
    sys.exit(main())
