"""Require hostearly_test to reject altered early-start rules.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O1"]
RULES = (SRC / "include/wkhostearly.h").read_text(encoding="utf-8")
TEST = (SRC / "qa/hostearly_test.c").read_text(encoding="utf-8")

CASES = (
    ("USB boot not left alone", "return *start == 0 ? WK_EARLY_HELD : WK_EARLY_DONE;", "return WK_EARLY_DONE;"),
    ("disabled host switched on", "if (now.start == 4) return WK_EARLY_DISABLED;", ""),
    ("disabled host switched on by the kit", "if (automatic && now.start == 4) return WK_EARLY_DISABLED;", ""),
    ("a refused on that changes a stopped off", "if (!automatic) {", "if (!automatic && state != WK_EARLY_GOING_BACK) {"),
    ("the kit's call without the refusals", "if (automatic && (result = wkEarlyRefused(o, &now)) != WK_EARLY_DONE) return result;", ""),
    ("order not checked", "return WkEarlyOrder(list) ? WK_EARLY_DONE : WK_EARLY_NO_ORDER;", "return WK_EARLY_DONE;"),
    ("an earlier host started early", "if ((host = o->host(o->context)) != 1) return host ? WK_EARLY_FAILED : WK_EARLY_OLD_HOST;", "(void)host;"),
    ("one class alone checked", "return group >= 0 && keyboard > group && pointer > group;",
     "return group >= 0 && keyboard > group && pointer >= -1;"),
    ("the user's off forgotten", "if (automatic && off) return WK_EARLY_USER_OFF;", ""),
    ("the user's off not marked", "(user && !o->setNumber(o->context, WK_EARLY_RECORD, \"UserOff\", 1))", "user < 0"),
    ("on keeps the off", "if (off && !o->remove(o->context, WK_EARLY_RECORD, \"UserOff\")) return WK_EARLY_FAILED;", ""),
    ("a stopped off not finished", "if (state == WK_EARLY_GOING_BACK || (off && state)) {", "if (state == 9) {"),
    ("a stopped off seen by its State alone", "if (state == WK_EARLY_GOING_BACK || (off && state)) {",
     "if (state == WK_EARLY_GOING_BACK) {"),
    ("a chosen group taken", "now.start == 2 || now.grouped != WK_EARLY_ABSENT ||", "now.start == 2 ||"),
    ("boot auto taken", "now.start == 2 || now.grouped != WK_EARLY_ABSENT ||", "now.grouped != WK_EARLY_ABSENT ||"),
    ("a chosen tag taken", " || now.tagged != WK_EARLY_ABSENT)\n            return WK_EARLY_KEPT;",
     ")\n            return WK_EARLY_KEPT;"),
    ("a later change overruled", "if (state == WK_EARLY_SET) return WK_EARLY_KEPT;", ""),
    ("a choice after a stopped on overruled", "return (wkEarlyStartIs(now, before) & WK_EARLY_IS_BEFORE) && tag &&", "return tag &&"),
    ("a group taken back after a stopped on overruled", "((group & WK_EARLY_IS_BEFORE) || (group && (tag & WK_EARLY_IS_OURS)))",
     "group"),
    ("a changed tag after a stopped on overruled", "WK_EARLY_IS_BEFORE) && tag &&", "WK_EARLY_IS_BEFORE) &&"),
    ("a stopped run shown as finished", "return state == WK_EARLY_SETTING || state == WK_EARLY_GOING_BACK || (off && state);",
     "return off && state;"),
    ("a group set after a stopped on put back", "if (group == WK_EARLY_IS_OURS && !(tag & WK_EARLY_IS_OURS)) {", "if (0) {"),
    ("that group not kept in the record",
     "if (!o->setText(o->context, WK_EARLY_RECORD, \"PreviousGroup\", now.group)) return 0;", ""),
    ("a Start set after a stopped on put back", "if (start == WK_EARLY_IS_OURS && !((tag", "if (0 && !((tag"),
    ("a Start beside the old tag put back", "!((tag & WK_EARLY_IS_OURS) && now.grouped", "!(now.grouped"),
    ("that Start not kept in the record",
     "if (!o->setNumber(o->context, WK_EARLY_RECORD, \"PreviousStart\", now.start)) return 0;", ""),
    ("a stopped on finished over a spoiled record",
     "if (state == WK_EARLY_SETTING && !wkEarlyRead(o, &before, 1)) return WK_EARLY_FAILED;",
     "if (state == WK_EARLY_SETTING && !wkEarlyRead(o, &before, 1)) before = now;"),
    ("on over a hand change without its State", "if (!applied && state && !(state == WK_EARLY_SETTING && wkEarlyHalfway(&now, &before))) {",
     "if (0) {"),
    ("a State of another type taken for none", "return state <= WK_EARLY_FOUND;", "return state != WK_EARLY_BAD;"),
    ("a spoiled record used", "int worst = record ? WK_EARLY_FOUND : WK_EARLY_OTHER;", "int worst = WK_EARLY_OTHER;"),
    ("a stopped on not finished", "if (!wkEarlyHalfway(&now, &before)) return WK_EARLY_KEPT;",
     "return WK_EARLY_KEPT;"),
    ("earlier values saved twice", "if (!state && !wkEarlySave(o, &now)) return WK_EARLY_FAILED;",
     "if (!wkEarlySave(o, &now)) return WK_EARLY_FAILED;"),
    ("a record begun before it is whole",
     "return o->setNumber(o->context, WK_EARLY_RECORD, \"PreviousStart\", v->start) &&",
     "return o->setNumber(o->context, WK_EARLY_RECORD, \"State\", WK_EARLY_SETTING) &&\n"
     "        o->setNumber(o->context, WK_EARLY_RECORD, \"PreviousStart\", v->start) &&"),
    ("a value taken over that cannot go back",
     "if (now->grouped == WK_EARLY_OTHER || now->tagged == WK_EARLY_OTHER) return WK_EARLY_KEPT;", "(void)now;"),
    ("tag left in place",
     "if (now.tagged == WK_EARLY_FOUND && !o->remove(o->context, WK_EARLY_SERVICE, \"Tag\")) return WK_EARLY_FAILED;", ""),
    ("Start before the group", "        /* Without a tag the host",
     "        if (!o->setNumber(o->context, WK_EARLY_SERVICE, \"Start\", now.start = 1)) return WK_EARLY_FAILED;\n"
     "        /* Without a tag the host"),
    ("earlier Start not put back", "if (start == WK_EARLY_IS_OURS) {", "if (start == 9) {"),
    ("changed Start overwritten", "if (start == WK_EARLY_IS_OURS) {", "if (start != WK_EARLY_IS_BEFORE) {"),
    ("changed group overwritten", "if (group == WK_EARLY_IS_OURS) {", "if (group != WK_EARLY_IS_BEFORE) {"),
    ("group letters not told apart", "wkEarlyExact(now->group, WK_EARLY_GROUP) ? WK_EARLY_IS_OURS",
     "wkEarlySame(now->group, WK_EARLY_GROUP) ? WK_EARLY_IS_OURS"),
    ("absent group put back as text", "o->remove(o->context, WK_EARLY_SERVICE, \"Group\"))) return 0;",
     "o->setText(o->context, WK_EARLY_SERVICE, \"Group\", \"\"))) return 0;"),
    ("tag not put back", "if (!o->setNumber(o->context, WK_EARLY_SERVICE, \"Tag\", before.tag)) return 0;", ""),
    ("record left behind", "if (!o->remove(o->context, WK_EARLY_RECORD, values[i])) return 0;",
     "if (i && !o->remove(o->context, WK_EARLY_RECORD, values[i])) return 0;"),
    ("record taken apart before State", "{ \"State\", \"PreviousStart\", \"PreviousGroup\", \"PreviousTag\" }",
     "{ \"PreviousStart\", \"PreviousGroup\", \"PreviousTag\", \"State\" }"),
    ("on not flushed", "return o->flush(o->context) && WkEarlyApplied(o) == 1 ? WK_EARLY_DONE", "return WkEarlyApplied(o) == 1 ? WK_EARLY_DONE"),
    ("off not flushed", "return !o->flush(o->context) ? WK_EARLY_FAILED : kept ?", "return kept ?"),
    ("change by hand not reported", ": kept ? WK_EARLY_KEPT : WK_EARLY_DONE;",
     ": kept ? WK_EARLY_DONE : WK_EARLY_DONE;"),
)


def run(folder, rules):
    (folder / "include").mkdir(exist_ok=True)
    (folder / "qa").mkdir(exist_ok=True)
    (folder / "include/wkhostearly.h").write_text(rules, encoding="utf-8", newline="\n")
    (folder / "qa/hostearly_test.c").write_text(TEST, encoding="utf-8", newline="\n")
    program = folder / "hostearly_test"
    built = subprocess.run([*CC, *FLAGS, "qa/hostearly_test.c", "-o", str(program)], cwd=folder,
                           capture_output=True, text=True, timeout=120)
    if built.returncode:
        raise SystemExit("hostearly_alter: a copy does not build\n" + built.stderr)
    return subprocess.run([str(program)], capture_output=True, text=True, timeout=120)


def main():
    done = 0
    with tempfile.TemporaryDirectory() as temporary:
        folder = Path(temporary)
        result = run(folder, RULES)
        if result.returncode or " 0 failures" not in result.stdout:
            raise SystemExit("hostearly_alter: the unaltered rules fail\n" + result.stdout[-2000:])
        for name, old, new in CASES:
            if RULES.count(old) != 1:
                raise SystemExit(f"hostearly_alter: {name}: {RULES.count(old)} places")
            result = run(folder, RULES.replace(old, new))
            if result.returncode != 1 or "FAIL " not in result.stdout:
                raise SystemExit(f"hostearly_alter: not rejected: {name}\n{result.stdout[-2000:]}")
            done += 1
    if done != len(CASES):
        raise SystemExit("hostearly_alter: not every copy ran")
    print(f"hostearly_alter: {done} of {len(CASES)} altered copies rejected")


if __name__ == "__main__":
    sys.exit(main())
