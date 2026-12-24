# HOSTCTL install /record and remove /files (design record 0197, section 4):
# hostctl_record_test.c over hostctl_record.h and the registry functions of
# hostctl.c, then the same with one fault planted at a time. Each altered
# copy must build and fail.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
UNDER = "hostctl_record_under_test.h"
COPIED = ("hostctl_inf.h", "hostctl_noclobber.h", "hostctl_remove.h", "hostctl_record_test.c")

ALTERATIONS = (
    ("the driver on from its first value", "    DWORD off = 4;\n", "    DWORD off = 3;\n"),
    ("no commit of the record before the files", "    if (result != ERROR_SUCCESS || !recCommit()) goto unwritten;\n    if (makeHost",
     "    if (result != ERROR_SUCCESS) goto unwritten;\n    if (makeHost"),
    ("done before the last commit", "    if (result == ERROR_SUCCESS && recCommit()) return 1;", "    if (result == ERROR_SUCCESS) return 1;"),
    ("a failed setting passed over", "    if (infImportHeld(held, &infRegistry, NULL) || !winmmMark(path, held, sound)) return ERROR_WRITE_FAULT;",
     "    (void)infImportHeld(held, &infRegistry, NULL);\n    (void)winmmMark(path, held, sound);"),
    ("another content taken for the same", "            if (size != file->Size || strcmp(hash, file->Hash)) {\n                recSay(q, \"refused\", known",
     "            if (0) {\n                recSay(q, \"refused\", known"),
    ("a file that was there called ours", "            file->Ours = old && old->Ours", "            file->Ours = 1 || (old && old->Ours"
     , " && !strcmp(old->Hash, hash);", " && !strcmp(old->Hash, hash));"),
    ("a file of the unfinished install not ours", "            file->Ours = old && old->Ours", "            file->Ours = 0 && old && old->Ours"),
    ("a changed file deleted", "            if (size == file->Size && !strcmp(hash, file->Hash) && !recUsed(path, file->Name, name)) break;\n            recList(q->Kept",
     "            if (!recUsed(path, file->Name, name)) break;\n            recList(q->Kept",
     "        switch (recDeleteDisk(path, file->Hash)) {", "        switch (recDeleteDisk(path, hash)) {"),
    ("a file changed after the look deleted", "        switch (recDeleteDisk(path, file->Hash)) {",
     "        if (recHashDisk(path, &size, hash) != 1) continue;\n        switch (recDeleteDisk(path, hash)) {"),
    ("a shared file deleted", " && !recUsed(path, file->Name, name)) break;", ") break;"),
    ("the record gone before the files", "    for (i = 0; i < r->Count; ++i) {\n        const RECFILE *file = &r->File[i];\n        if (!hcJoin(path, drivers",
     "    recForget(name);\n    recCommit();\n    for (i = 0; i < r->Count; ++i) {\n        const RECFILE *file = &r->File[i];\n        if (!hcJoin(path, drivers"),
    ("the key gone before the driver is off and the sound back", "    LONG result = recTurn(name, 4);\n    int i;\n",
     "    LONG result = 0;\n    int i;\n"),
    ("the departing driver still counted for the sound", "        result = RegDeleteValue(key, WINMM_MARK);\n", "        result = 0;\n"),
    ("the names free before the restart", "    if (recAway(name)) {", "    if (0) {",
     "        if (recAway(file->Name)) {", "        if (0) {"),
    ("a working driver installed over", "    if (state == REC_DRIVER_ON || (state && !marked)) {", "    if (state && !marked) {"),
    ("another program's key that is off written to", "    if (state == REC_DRIVER_ON || (state && !marked)) {", "    if (state == REC_DRIVER_ON) {"),
    ("a record believed for another's key that is off, by install", "    if (state == REC_DRIVER_ON || (state && !marked)) {",
     "    if (state == REC_DRIVER_ON || (state && !found)) {"),
    ("a record believed for another's key that is off, by remove", "    if (state && found) {\n        int marked", "    if (state == REC_DRIVER_ON && found) {\n        int marked"),
    ("another's settings taken for a cut install", "        if (!hcSame(name, \"Start\") && ", "        if (0 && !hcSame(name, \"Start\") && "),
    ("another's subkey taken for a cut install", "    if (result == ERROR_SUCCESS || result == ERROR_MORE_DATA) return 0;\n    if (result != ERROR_NO_MORE",
     "    if (0) return 0;\n    if (0 && result != ERROR_NO_MORE"),
    ("a cut install taken for another's", "    if (result == ERROR_FILE_NOT_FOUND) marked = recBare(key);", "    if (result == ERROR_FILE_NOT_FOUND) marked = 0;"),
    ("a record believed for another's driver", "    if (theirs) {", "    if (0) {"),
    ("another's driver removed without the question", "    if (foreign != theirs) {", "    if (foreign && !theirs) {"),
    ("an earlier try's file forgotten", "        if (!recFind(&now, before.File[i].Name)) now.File[now.Count++] = before.File[i];", "        ;"),
    ("a file deleted whose names are not known", "    if (!recNamesDisk(path, whole, alias)) return 1;", "    recNamesDisk(path, whole, alias);"),
    ("the short name passed over", "           (*alias && !hcSame(alias, file) && recUsedName(alias, name));", "           0;"),
    ("a second try that forgets the restart", "    if (state == REC_DRIVER_ON || recAway(name) == 1) q->State", "    if (state == REC_DRIVER_ON) q->State"),
    ("a host made halfway taken for whole", "!there || recHostHalf(), &on", "!there, &on"),
    ("a planned file taken for a placed one", "        if (old) now.File[i] = *old;\n        else now.File[i].Ours = 0;\n", "        (void)old;\n"),
    ("ownership carried over to other content", "        if (old) now.File[i] = *old;\n        else now.File[i].Ours = 0;\n", "        now.File[i].Ours = old && old->Ours;\n"),
    ("a file put there meanwhile not looked at", "        if (recHashDisk(path, &size, hash) != 1 || size != file->Size || strcmp(hash, file->Hash)) {\n            recSay(q, \"unfinished\", \"file\"",
     "        if (0) {\n            recSay(q, \"unfinished\", \"file\""),
    ("a file another program was first with called ours", "            file->Ours = 0;\n            result = recWrite(name, now);", "            result = recWrite(name, now);"),
    ("a start from USB passed over", "    if (why && strcmp(why, \"hostoff\")", "    if (0 && why && strcmp(why, \"hostoff\")"),
)


def between(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at)]


def main():
    source = (SRC / "qa/hostctl.c").read_text(encoding="ascii")
    under = (between(source, "/* Registry adapter for the INF reader.", "/* The file operations of hostctl_lib.h") +
             between(source, "/* A held INF is of the class of sound", "static int winmmMark(const char *key") +
             between(source, "static int winmmMark(const char *key", "static int installLocked(") +
             between(source, "#include \"hostctl_remove.h\"", "static int removeDriver(") +
             (SRC / "qa/hostctl_record.h").read_text(encoding="ascii"))
    files = {name: (SRC / "qa" / name).read_text(encoding="ascii") for name in COPIED}
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as folder:
        folder = Path(folder)
        exe = folder / "test"
        for name, text in files.items():
            (folder / name).write_text(text, encoding="ascii")

        def run(text):
            (folder / UNDER).write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-Wno-unused-function", "-Wno-format-overflow",
                                 "-Wno-format-truncation", "-Wno-clobbered", "-Wno-unused-variable", "-Wno-unused-but-set-variable",
                                 "-Wno-unused-parameter", str(folder / "hostctl_record_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, encoding="latin-1", timeout=300)

        result = run(under)
        print(result.stdout, end="")
        if result.returncode:
            return 1
        missed = 0
        for what, *changes in ALTERATIONS:
            text = under
            for old, new in zip(changes[::2], changes[1::2]):
                if text.count(old) != 1:
                    print("%s: the text is there %d times" % (what, text.count(old)))
                    return 1
                text = text.replace(old, new)
            result = run(text)
            if not result.returncode:
                print("not found: %s" % what)
                missed += 1
        print("hostctl_record_test: %d altered copies, %d not found" % (len(ALTERATIONS), missed))
        return missed != 0


if __name__ == "__main__":
    sys.exit(main())
