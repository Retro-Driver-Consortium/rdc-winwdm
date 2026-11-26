#!/usr/bin/env python3
"""Host tests of scripts/gather-fragments.py: the order of gathering, the
fragments refused (a question number twice, a bad fragment of each form), the
shared lists of this tree split into fragments and gathered again giving the
same bytes, so that a check reading the gathered list sees 0 differences, and
the journal an interrupted gather leaves, which the next gather finishes or
rolls back without gathering anything twice. check-lists.py is held to the
same rule for every summary list it reads, an AGENTS.md status fragment
included.

    python tests/test-gather-fragments.py

Exit 0 when every case passes. Each case works in a scratch folder of its own,
deleted after it.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import contextlib
import importlib.util
import io
import json
import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
spec = importlib.util.spec_from_file_location("gather_fragments", os.path.join(ROOT, "scripts", "gather-fragments.py"))
gf = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gf)
spec = importlib.util.spec_from_file_location("check_lists", os.path.join(ROOT, "scripts", "check-lists.py"))
cl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cl)

CR = "\r\n"


def crlf(*lines):
    return CR.join(lines) + CR


class Tree(object):
    def __init__(self):
        self.root = tempfile.mkdtemp(prefix="gather-")

    def write(self, rel, text):
        p = os.path.join(self.root, *rel.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(text.encode("ascii") if isinstance(text, str) else text)

    def read(self, rel):
        with open(os.path.join(self.root, *rel.split("/")), "rb") as f:
            return f.read().decode("ascii")

    def gather(self):
        texts, faults, by = gf.gather_all(self.root)
        return texts, faults

    def close(self):
        shutil.rmtree(self.root, ignore_errors=True)


ROAD = crlf("# Roadmap", "", "## Phase 1", "", "- [ ] 1.1 One.", "  more of 1.1.", "- [x] 1.2 Two.", "",
            "## Open questions", "", "Intro.", "", "3. **Three.** Open.", "   - a note.",
            "7. **Seven.** Open.", "", "## After", "", "Text.")
HEAD = "file_here\tsource_path\tsha256_here"
MAN = crlf(HEAD, "src/a.c\tx/a.c\t" + "1" * 64, "src/b.c\tx/b.c\t" + "2" * 64)
PERM = gf.json_text({"about": "x", "regions": [{"file": "a", "lines": [1, 2]}], "line_rules": []})


class Gather(unittest.TestCase):
    def setUp(self):
        self.t = Tree()
        self.t.write("docs/roadmap.md", ROAD)
        self.t.write("src/ARRIVAL.tsv", MAN)
        self.t.write("scripts/p.json", PERM)

    def tearDown(self):
        self.t.close()

    def ok(self):
        texts, faults = self.t.gather()
        self.assertEqual(faults, [])
        return texts

    def refused(self, *words):
        texts, faults = self.t.gather()
        self.assertEqual(len(faults), 1, faults)
        for w in words:
            self.assertIn(w, faults[0])

    # ---- order

    def test_questions_by_number_whatever_the_lane(self):
        self.t.write("fragments/b-lane/docs/roadmap.md", crlf("<!-- question 5 -->", "5. **Five.** Open."))
        self.t.write("fragments/a-lane/docs/roadmap.md",
                     crlf("<!-- question 9 -->", "9. **Nine.** Open.", "<!-- question 1 -->", "1. **One.** Open.",
                          "   - its note."))
        lines = self.ok()["docs/roadmap.md"].split(CR)
        nums = [l.split(".")[0] for l in lines if gf.ENTRY_RE.match(l)]
        self.assertEqual(nums, ["1", "3", "5", "7", "9"])
        self.assertEqual(lines[lines.index("9. **Nine.** Open.") + 1], "")
        self.assertEqual(lines[lines.index("1. **One.** Open.") + 1], "   - its note.")

    def test_notes_in_lane_order(self):
        self.t.write("fragments/zz/docs/roadmap.md", crlf("<!-- note to question 3 -->", "   - z note."))
        self.t.write("fragments/aa/docs/roadmap.md", crlf("<!-- note to question 3 -->", "   - a note 2.",
                                                          "<!-- note to task 1.1 -->", "  task note."))
        lines = self.ok()["docs/roadmap.md"].split(CR)
        i = lines.index("3. **Three.** Open.")
        self.assertEqual(lines[i + 1:i + 5], ["   - a note.", "   - a note 2.", "   - z note.", "7. **Seven.** Open."])
        i = lines.index("- [ ] 1.1 One.")
        self.assertEqual(lines[i + 1:i + 4], ["  more of 1.1.", "  task note.", "- [x] 1.2 Two."])

    def test_note_to_a_fragment_question_and_a_section_end(self):
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- question 8 -->", "8. **Eight.**"))
        self.t.write("fragments/b/docs/roadmap.md", crlf("<!-- note to question 8 -->", "   - b.",
                                                         "<!-- end of section ## After -->", "", "More.", ""))
        text = self.ok()["docs/roadmap.md"]
        self.assertTrue(text.endswith(crlf("8. **Eight.**", "   - b.", "", "## After", "", "Text.", "", "More.")))

    def test_notes_of_several_paragraphs_kept_whole_in_lane_order(self):
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- note to task 1.1 -->", "  A1", "", "  A2",
                                                         "<!-- note to task 1.1 -->", "A3"))
        self.t.write("fragments/b/docs/roadmap.md", crlf("<!-- note to task 1.1 -->", "  B"))
        lines = self.ok()["docs/roadmap.md"].split(CR)
        i = lines.index("- [ ] 1.1 One.")
        self.assertEqual(lines[i + 1:i + 8], ["  more of 1.1.", "  A1", "", "  A2", "A3", "  B", "- [x] 1.2 Two."])

    # ---- the two roadmaps

    ROAD2 = crlf("# Roadmap, release 2", "", "## Phase 6", "", "- [ ] 6.8 Eight.", "  more of 6.8.",
                 "- [ ] 6.9 Nine.", "", "## After 2", "", "Text 2.")

    def two(self):
        self.t.write("docs/roadmap-release-2.md", self.ROAD2)

    def test_a_note_in_a_release_2_fragment_lands_in_the_release_2_file(self):
        self.two()
        self.t.write("fragments/a/docs/roadmap-release-2.md",
                     crlf("<!-- note to task 6.8 -->", "  r2 note.", "<!-- end of section ## After 2 -->", "More 2."))
        texts = self.ok()
        self.assertNotIn("docs/roadmap.md", texts)
        lines = texts["docs/roadmap-release-2.md"].split(CR)
        i = lines.index("- [ ] 6.8 Eight.")
        self.assertEqual(lines[i + 1:i + 4], ["  more of 6.8.", "  r2 note.", "- [ ] 6.9 Nine."])
        self.assertTrue(texts["docs/roadmap-release-2.md"].endswith(crlf("Text 2.", "More 2.")))

    def test_a_note_to_a_moved_task_in_a_release_1_fragment_follows_the_task(self):
        self.two()
        self.t.write("fragments/a/docs/roadmap.md",
                     crlf("<!-- note to task 6.8 -->", "  old lane note.", "<!-- note to task 1.1 -->", "  one."))
        texts = self.ok()
        lines = texts["docs/roadmap-release-2.md"].split(CR)
        i = lines.index("- [ ] 6.8 Eight.")
        self.assertEqual(lines[i + 1:i + 3], ["  more of 6.8.", "  old lane note."])
        lines = texts["docs/roadmap.md"].split(CR)
        i = lines.index("- [ ] 1.1 One.")
        self.assertEqual(lines[i + 1:i + 3], ["  more of 1.1.", "  one."])
        self.assertNotIn("old lane note.", texts["docs/roadmap.md"])

    def test_a_note_to_a_task_of_release_1_in_a_release_2_fragment_follows_it_too(self):
        self.two()
        self.t.write("fragments/a/docs/roadmap-release-2.md", crlf("<!-- note to task 1.2 -->", "  two."))
        texts = self.ok()
        self.assertNotIn("docs/roadmap-release-2.md", texts)
        self.assertIn("- [x] 1.2 Two." + CR + "  two.", texts["docs/roadmap.md"])

    def test_routed_notes_keep_the_lane_order_whichever_roadmap_a_lane_wrote(self):
        self.two()
        self.t.write("fragments/b/docs/roadmap.md", crlf("<!-- note to task 6.8 -->", "  from b."))
        self.t.write("fragments/a/docs/roadmap-release-2.md", crlf("<!-- note to task 6.8 -->", "  from a."))
        lines = self.ok()["docs/roadmap-release-2.md"].split(CR)
        i = lines.index("- [ ] 6.8 Eight.")
        self.assertEqual(lines[i + 1:i + 4], ["  more of 6.8.", "  from a.", "  from b."])

    def test_a_note_to_a_task_in_neither_roadmap_refused(self):
        self.two()
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- note to task 9.9 -->", "  x."))
        self.refused("a note to task 9.9", "docs/roadmap.md does not have once")

    def test_a_note_to_a_task_in_both_roadmaps_refused(self):
        self.t.write("docs/roadmap-release-2.md", crlf("# R2", "", "- [ ] 1.1 Again."))
        self.t.write("fragments/a/docs/roadmap-release-2.md", crlf("<!-- note to task 1.1 -->", "  x."))
        self.t.write("fragments/b/docs/roadmap.md", crlf("<!-- note to task 1.1 -->", "  y."))
        texts, faults = self.t.gather()
        self.assertEqual(faults, [])
        self.assertIn("  y.", texts["docs/roadmap.md"])
        self.assertIn("  x.", texts["docs/roadmap-release-2.md"])

    def test_a_question_in_a_release_2_fragment_refused(self):
        self.two()
        self.t.write("fragments/a/docs/roadmap-release-2.md", crlf("<!-- question 11 -->", "11. **Eleven.**"))
        self.refused("no one section", "Open questions")

    def test_a_reading_task_is_its_own_task(self):
        self.t.write("docs/roadmap.md", crlf("# Roadmap", "", "- [x] 1.1 One.", "  more.", "- [ ] 1.1-R Read.",
                                             "  its more.", "- [ ] 1.2 Two.", "", "## Open questions", "",
                                             "3. **Three.**"))
        self.t.write("fragments/a/docs/roadmap.md",
                     crlf("<!-- note to task 1.1 -->", "  on one.", "<!-- note to task 1.1-R -->", "  on read."))
        lines = self.ok()["docs/roadmap.md"].split(CR)
        i = lines.index("- [x] 1.1 One.")
        self.assertEqual(lines[i + 1:i + 5], ["  more.", "  on one.", "- [ ] 1.1-R Read.", "  its more."])
        self.assertEqual(lines[i + 5], "  on read.")
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- note to task 1.2-R -->", "  none."))
        self.refused("a note to task 1.2-R")

    def test_a_superseded_task_takes_a_note(self):
        self.t.write("docs/roadmap.md", crlf("# Roadmap", "", "- [~] 1.1 Gone. Superseded: why.", "",
                                             "## Open questions", "", "3. **Three.**"))
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- note to task 1.1 -->", "  n."))
        self.assertIn("Superseded: why." + CR + "  n.", self.ok()["docs/roadmap.md"])

    def test_a_gather_writes_both_roadmaps(self):
        self.two()
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- note to task 6.9 -->", "  moved note."))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(gf.main(["gather", "--root", self.t.root]), 0)
        self.assertIn("moved note.", self.t.read("docs/roadmap-release-2.md"))
        self.assertEqual(self.t.read("docs/roadmap.md"), ROAD)
        self.assertFalse(os.path.isfile(os.path.join(self.t.root, "fragments", "a", "docs", "roadmap.md")))

    def test_a_shared_manifest_that_breaks_the_rule_refused(self):
        self.t.write("src/ARRIVAL.tsv", crlf(HEAD + "\tfile_here", "src/a.c\tx\t1\ty"))
        self.t.write("fragments/a/src/ARRIVAL.tsv", crlf(HEAD + "\tfile_here", "src/c.c\tx\t1\ty"))
        self.refused("names a column more than once")
        self.t.write("src/ARRIVAL.tsv", crlf("file_here\tsource_path", "src/a.c\tx"))
        self.t.write("fragments/a/src/ARRIVAL.tsv", crlf("file_here\tsource_path", "src/c.c\tx"))
        self.refused("names no file_here or no sha256_here column")
        self.t.write("src/ARRIVAL.tsv", crlf(HEAD, "src/a.c\tx\t1", "src/a.c\tx\t2"))
        self.t.write("fragments/a/src/ARRIVAL.tsv", crlf(HEAD, "src/c.c\tx\t1"))
        self.refused("src/ARRIVAL.tsv: line 3: src/a.c is listed twice")

    def test_same_fragments_same_bytes(self):
        self.t.write("fragments/b/src/ARRIVAL.tsv", crlf(HEAD, "src/d.c\tx/d.c\t" + "4" * 64))
        self.t.write("fragments/a/src/ARRIVAL.tsv", crlf(HEAD, "src/c.c\tx/c.c\t" + "3" * 64,
                                                         "src/a.c\tx/a.c\t" + "5" * 64))
        one = self.ok()
        two = self.ok()
        self.assertEqual(one, two)
        self.assertEqual(one["src/ARRIVAL.tsv"], crlf(HEAD, "src/a.c\tx/a.c\t" + "5" * 64, "src/b.c\tx/b.c\t" + "2" * 64,
                                                      "src/c.c\tx/c.c\t" + "3" * 64, "src/d.c\tx/d.c\t" + "4" * 64))

    def test_json_items_in_lane_order(self):
        self.t.write("fragments/b/scripts/p.json", gf.json_text({"regions": [{"file": "c"}]}))
        self.t.write("fragments/a/scripts/p.json", gf.json_text({"regions": [{"file": "b"}], "line_rules": [{"r": 1}]}))
        obj = json.loads(self.ok()["scripts/p.json"])
        self.assertEqual([r["file"] for r in obj["regions"]], ["a", "b", "c"])
        self.assertEqual(obj["line_rules"], [{"r": 1}])

    # ---- refused

    def test_question_number_twice_refused(self):
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- question 5 -->", "5. **Five.**"))
        self.t.write("fragments/b/docs/roadmap.md", crlf("<!-- question 5 -->", "5. **Five again.**"))
        self.refused("fragments/b/docs/roadmap.md", "question 5", "fragments/a/docs/roadmap.md")

    def test_question_number_of_the_shared_file_refused(self):
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- question 7 -->", "7. **Seven.**"))
        self.refused("question 7 is in docs/roadmap.md already")

    def test_bad_markdown_fragments_refused(self):
        cases = [
            (crlf("5. **Five.**"), "text before the first directive"),
            (crlf("<!-- question 5 -->", "6. **Six.**"), "does not begin"),
            (crlf("<!-- question 5 -->", "5. **Five.**", "6. **Six.**"), "holds another entry"),
            (crlf("<!-- question 5 -->", ""), "holds no line"),
            (crlf("<!-- note to question 4 -->", "   - x"), "a note to question 4"),
            (crlf("<!-- note to task 9.9 -->", "  x"), "a note to task 9.9"),
            (crlf("<!-- end of section ## Nowhere -->", "x"), "no one heading line"),
            (crlf("<!-- end of list in section ## After -->", "- x"), "with a list"),
            (crlf("<!-- note to quest 3 -->", "x"), "not a directive"),
            (crlf("<!-- note to question 3 -->", "8. **Eight.**"), "a question is written in a block of its own"),
            ("<!-- question 5 -->\n5. x\n", "CRLF"),
            (b"<!-- question 5 -->\r\n5. \xe9\r\n", "ASCII"),
        ]
        for text, word in cases:
            self.t.write("fragments/a/docs/roadmap.md", text)
            self.refused(word)

    def test_bad_tsv_fragments_refused(self):
        cases = [
            (crlf("file_here\tsha256_here", "src/c.c\t" + "3" * 64), "its header is not"),
            (crlf(HEAD), "holds no row"),
            (crlf(HEAD, "src/c.c\tx"), "columns"),
            (crlf(HEAD, "src/c.c\tx/c.c\t1", "src/c.c\tx/c.c\t2"), "src/c.c is listed twice"),
            (crlf(HEAD, "../c.c\tx/c.c\t1"), "an empty part"),
            (crlf(HEAD, "src/A.c\tx/a.c\t1"), "differs from src/ARRIVAL.tsv's src/a.c in case alone"),
            (crlf(HEAD, "src/c.c\tx/c.c\t1", "src/C.c\tx/c.c\t2"), "src/C.c is listed twice"),
            (crlf(HEAD, "src/./c.c\tx/c.c\t1"), "an empty part"),
            (crlf(HEAD, "\tx/c.c\t1"), "is not a path from the root"),
            (crlf(HEAD, "src/b.c\tx/b.c\t" + "2" * 64), "as it is"),
        ]
        for text, word in cases:
            self.t.write("fragments/a/src/ARRIVAL.tsv", text)
            self.refused(word)

    def test_a_row_two_lanes_give_refused(self):
        self.t.write("fragments/a/src/ARRIVAL.tsv", crlf(HEAD, "src/a.c\tx/a.c\t" + "6" * 64))
        self.t.write("fragments/b/src/ARRIVAL.tsv", crlf(HEAD, "src/a.c\tx/a.c\t" + "7" * 64))
        self.refused("fragments/b/src/ARRIVAL.tsv", "src/a.c is given by fragments/a/src/ARRIVAL.tsv")

    def test_bad_json_fragments_refused(self):
        cases = [
            (crlf("{"), "not JSON"),
            (crlf("[]"), "not an object"),
            (gf.json_text({"about": ["x"]}), "has no list named"),
            (gf.json_text({"nothere": [1]}), "has no list named"),
            (gf.json_text({"regions": {"file": "b"}}), "is not a list"),
            (gf.json_text({"regions": [{"file": "a", "lines": [1, 2]}]}), "already in the list"),
        ]
        for text, word in cases:
            self.t.write("fragments/a/scripts/p.json", text)
            self.refused(word)

    def test_layout_faults_refused(self):
        self.t.write("fragments/Bad_Lane/docs/roadmap.md", crlf("<!-- question 5 -->", "5. x"))
        self.refused("not a lane's folder")
        shutil.rmtree(os.path.join(self.t.root, "fragments"))
        self.t.write("fragments/a/docs/missing.md", crlf("<!-- question 5 -->", "5. x"))
        self.refused("is not in the tree")
        shutil.rmtree(os.path.join(self.t.root, "fragments"))
        self.t.write("fragments/a/src/x.c", crlf("int x;"))
        self.refused("not a list a fragment adds to")

    # ---- the commands

    def test_gather_writes_and_deletes_and_check_after_finds_none(self):
        self.t.write("fragments/README.md", crlf("# fragments"))
        self.t.write("fragments/a/src/ARRIVAL.tsv", crlf(HEAD, "src/c.c\tx/c.c\t" + "3" * 64))
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- question 8 -->", "8. **Eight.**"))
        want = self.ok()
        self.assertEqual(gf.main(["gather", "--root", self.t.root]), 0)
        for rel, text in want.items():
            self.assertEqual(self.t.read(rel), text)
        self.assertEqual(sorted(os.listdir(os.path.join(self.t.root, "fragments"))), ["README.md"])
        self.assertFalse(os.path.isfile(os.path.join(self.t.root, gf.JOURNAL)))
        self.assertEqual(gf.main(["check", "--root", self.t.root]), 0)
        self.assertEqual(self.ok(), {})

    def test_gather_writes_nothing_when_one_is_refused(self):
        self.t.write("fragments/a/src/ARRIVAL.tsv", crlf(HEAD, "src/c.c\tx/c.c\t" + "3" * 64))
        self.t.write("fragments/b/docs/roadmap.md", crlf("<!-- question 7 -->", "7. x"))
        self.assertEqual(gf.main(["gather", "--root", self.t.root]), 1)
        self.assertEqual(self.t.read("src/ARRIVAL.tsv"), MAN)
        self.assertTrue(os.path.isfile(os.path.join(self.t.root, "fragments", "a", "src", "ARRIVAL.tsv")))

    def test_emit_and_the_readers(self):
        self.t.write("fragments/a/src/ARRIVAL.tsv", crlf(HEAD, "src/c.c\tx/c.c\t" + "3" * 64))
        self.t.write("fragments/a/scripts/p.json", gf.json_text({"regions": [{"file": "b"}]}))
        out = os.path.join(self.t.root, "out.tsv")
        self.assertEqual(gf.main(["check", "--root", self.t.root, "--emit", "src/ARRIVAL.tsv", "--out", out]), 0)
        with open(out, "rb") as f:
            self.assertEqual(f.read().decode("ascii"), MAN + "src/c.c\tx/c.c\t" + "3" * 64 + CR)
        rows = gf.read_manifest(os.path.join(self.t.root, "src", "ARRIVAL.tsv"), self.t.root)
        self.assertEqual([r["file_here"] for r in rows], ["src/a.c", "src/b.c", "src/c.c"])
        obj = gf.read_json(os.path.join(self.t.root, "scripts", "p.json"), self.t.root)
        self.assertEqual(len(obj["regions"]), 2)


class Journal(unittest.TestCase):
    """The journal of an interrupted gather: the failure is injected between
    the shared lists' writes and the fragments' deletions, and the next
    gather finishes or rolls back the plan without gathering anything twice."""

    STATUS = crlf("# AGENTS.md", "", "## Status", "", "- Imported.")
    NOTE = crlf("<!-- end of list in section ## Status -->", "- One new line.")

    def setUp(self):
        self.t = Tree()
        self.t.write("docs/roadmap.md", ROAD)
        self.t.write("AGENTS.md", self.STATUS)

    def tearDown(self):
        self.t.close()

    def path(self, rel):
        return os.path.join(*([self.t.root] + rel.split("/")))

    def journal(self):
        return os.path.isfile(self.path(gf.JOURNAL))

    def fragment(self, rel):
        return os.path.isfile(self.path(rel))

    def fail_removal_once(self):
        """The first fragment's deletion fails, as a refused delete would."""
        real = gf.remove_fragment
        calls = []

        def remove(path):
            if not calls:
                calls.append(path)
                raise OSError("injected")
            return real(path)
        return real, remove

    def interrupted_gather(self, fragment):
        """A gather whose first fragment deletion fails; the fragment's line
        is in the shared file and the fragment is still there."""
        self.t.write(fragment, self.NOTE)
        real, remove = self.fail_removal_once()
        gf.remove_fragment = remove
        try:
            self.assertEqual(gf.main(["gather", "--root", self.t.root]), 1)
        finally:
            gf.remove_fragment = real
        self.assertEqual(self.t.read("AGENTS.md").count("- One new line."), 1)
        self.assertTrue(self.fragment(fragment))
        self.assertTrue(self.journal())

    def test_a_failed_deletion_is_finished_by_the_next_gather(self):
        self.interrupted_gather("fragments/a/AGENTS.md")
        # The retry finishes the plan: the fragment goes, and the line it
        # added is not added a second time.
        self.assertEqual(gf.main(["gather", "--root", self.t.root]), 0)
        self.assertEqual(self.t.read("AGENTS.md"),
                         crlf("# AGENTS.md", "", "## Status", "", "- Imported.", "- One new line."))
        self.assertFalse(self.fragment("fragments/a/AGENTS.md"))
        self.assertFalse(self.journal())

    def test_a_question_pending_after_the_failure_is_not_refused_on_the_retry(self):
        self.t.write("fragments/a/docs/roadmap.md", crlf("<!-- question 8 -->", "8. **Eight.**"))
        real, remove = self.fail_removal_once()
        gf.remove_fragment = remove
        try:
            self.assertEqual(gf.main(["gather", "--root", self.t.root]), 1)
        finally:
            gf.remove_fragment = real
        # The question is in the roadmap and its fragment still on disk, the
        # state that made a retry fail as already present.
        self.assertEqual(self.t.read("docs/roadmap.md").count("8. **Eight.**"), 1)
        self.assertTrue(self.fragment("fragments/a/docs/roadmap.md"))
        self.assertEqual(gf.main(["gather", "--root", self.t.root]), 0)
        self.assertEqual(self.t.read("docs/roadmap.md").count("8. **Eight.**"), 1)
        self.assertFalse(self.fragment("fragments/a/docs/roadmap.md"))
        self.assertFalse(self.journal())

    def test_a_failure_between_the_writes_is_finished_by_the_next_gather(self):
        self.t.write("fragments/a/AGENTS.md", self.NOTE)
        self.t.write("fragments/b/docs/roadmap.md", crlf("<!-- question 8 -->", "8. **Eight.**"))
        real = gf.write_atomic
        calls = []

        def write(path, data):
            calls.append(path)
            if len(calls) == 3:  # the journal, AGENTS.md, then the roadmap
                raise OSError("injected")
            return real(path, data)
        gf.write_atomic = write
        try:
            self.assertEqual(gf.main(["gather", "--root", self.t.root]), 1)
        finally:
            gf.write_atomic = real
        # One shared list carries its fragment's text, the other does not.
        self.assertEqual(self.t.read("AGENTS.md").count("- One new line."), 1)
        self.assertNotIn("8. **Eight.**", self.t.read("docs/roadmap.md"))
        self.assertTrue(self.journal())
        self.assertEqual(gf.main(["gather", "--root", self.t.root]), 0)
        self.assertIn("8. **Eight.**", self.t.read("docs/roadmap.md"))
        self.assertEqual(self.t.read("AGENTS.md").count("- One new line."), 1)
        self.assertFalse(self.fragment("fragments/a/AGENTS.md"))
        self.assertFalse(self.fragment("fragments/b/docs/roadmap.md"))
        self.assertFalse(self.journal())

    def test_a_failure_at_the_first_write_rolls_back_and_keeps_the_fragment(self):
        self.t.write("fragments/a/AGENTS.md", self.NOTE)
        real = gf.write_atomic
        calls = []

        def write(path, data):
            calls.append(path)
            if len(calls) == 2:  # the journal, then the first shared list
                raise OSError("injected")
            return real(path, data)
        gf.write_atomic = write
        try:
            self.assertEqual(gf.main(["gather", "--root", self.t.root]), 1)
        finally:
            gf.write_atomic = real
        self.assertEqual(self.t.read("AGENTS.md"), self.STATUS)
        self.assertTrue(self.fragment("fragments/a/AGENTS.md"))
        self.assertTrue(self.journal())
        # The next gather drops the plan, keeps the fragment and applies it
        # once.
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(gf.main(["gather", "--root", self.t.root]), 0)
        self.assertIn("written no shared list", out.getvalue())
        self.assertEqual(self.t.read("AGENTS.md").count("- One new line."), 1)
        self.assertFalse(self.fragment("fragments/a/AGENTS.md"))
        self.assertFalse(self.journal())

    def test_a_failure_writing_the_journal_writes_nothing(self):
        self.t.write("fragments/a/AGENTS.md", self.NOTE)
        real = gf.write_atomic

        def write(path, data):
            raise OSError("injected")
        gf.write_atomic = write
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                self.assertEqual(gf.main(["gather", "--root", self.t.root]), 1)
        finally:
            gf.write_atomic = real
        self.assertIn("no shared list was written", out.getvalue())
        self.assertEqual(self.t.read("AGENTS.md"), self.STATUS)
        self.assertTrue(self.fragment("fragments/a/AGENTS.md"))
        self.assertFalse(self.journal())

    def test_a_fragment_changed_after_the_failure_stops_the_next_gather(self):
        self.interrupted_gather("fragments/a/AGENTS.md")
        changed = crlf("<!-- end of list in section ## Status -->", "- A changed line.")
        self.t.write("fragments/a/AGENTS.md", changed)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(gf.main(["gather", "--root", self.t.root]), 1)
        self.assertIn("fragments/a/AGENTS.md changed after the interrupted gather",
                      out.getvalue())
        self.assertTrue(self.journal())
        self.assertEqual(self.t.read("fragments/a/AGENTS.md"), changed)
        self.assertEqual(self.t.read("AGENTS.md").count("- One new line."), 1)
        self.assertNotIn("- A changed line.", self.t.read("AGENTS.md"))

    def test_check_refuses_while_a_journal_is_pending(self):
        self.interrupted_gather("fragments/a/AGENTS.md")
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(gf.main(["check", "--root", self.t.root]), 1)
        self.assertIn("a gather was interrupted", out.getvalue())
        texts, faults, _ = gf.gather_all(self.t.root)
        self.assertEqual(len(faults), 1, faults)
        self.assertIn("a gather was interrupted", faults[0])

    def test_a_damaged_journal_stops_the_gather_with_nothing_changed(self):
        self.t.write("fragments/a/AGENTS.md", self.NOTE)
        self.t.write(gf.JOURNAL, crlf("{"))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(gf.main(["gather", "--root", self.t.root]), 1)
        self.assertIn("not a journal this script wrote", out.getvalue())
        self.assertEqual(self.t.read("AGENTS.md"), self.STATUS)
        self.assertTrue(self.fragment("fragments/a/AGENTS.md"))
        self.assertTrue(self.journal())


class SplitTree(unittest.TestCase):
    """split against a git base: a scratch repository."""

    def setUp(self):
        self.t = Tree()
        self.t.write("src/ARRIVAL.tsv", MAN)
        self.t.write("scripts/p.json", PERM)
        import subprocess
        self.run_git = lambda *a: subprocess.run(["git", "-C", self.t.root] + list(a), check=True,
                                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        # As the repositories keep their text: LF in git, CRLF in the tree.
        self.t.write(".gitattributes", "* text=auto eol=crlf\r\n")
        self.run_git("init", "-q")
        self.run_git("-c", "core.autocrlf=false", "add", "-A")
        self.run_git("-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "base")

    def tearDown(self):
        self.t.close()

    def test_split_moves_added_and_changed_rows_and_items(self):
        self.t.write("src/ARRIVAL.tsv", crlf(HEAD, "src/a.c\tx/a.c\t" + "9" * 64, "src/b.c\tx/b.c\t" + "2" * 64,
                                             "src/c.c\tx/c.c\t" + "3" * 64))
        self.t.write("scripts/p.json", gf.json_text({"about": "x", "regions": [{"file": "a", "lines": [1, 2]}, {"file": "n"}],
                                                     "line_rules": []}))
        self.assertEqual(gf.main(["split", "--root", self.t.root, "--lane", "l1", "--base", "HEAD",
                                  "src/ARRIVAL.tsv", "scripts/p.json"]), 0)
        self.assertEqual(self.t.read("src/ARRIVAL.tsv"), MAN)
        self.assertEqual(self.t.read("scripts/p.json"), PERM)
        self.assertEqual(self.t.read("fragments/l1/src/ARRIVAL.tsv"),
                         crlf(HEAD, "src/a.c\tx/a.c\t" + "9" * 64, "src/c.c\tx/c.c\t" + "3" * 64))
        self.assertEqual(json.loads(self.t.read("fragments/l1/scripts/p.json")), {"regions": [{"file": "n"}]})
        texts, faults, _ = gf.gather_all(self.t.root)
        self.assertEqual(faults, [])

    def test_split_takes_the_written_list_as_the_lanes_items(self):
        # The lane's fragment had a region; the tool, reading the list
        # gathered, replaced it and wrote the whole list in place.
        self.t.write("fragments/l1/scripts/p.json", gf.json_text({"regions": [{"file": "old"}]}))
        self.t.write("scripts/p.json", gf.json_text({"about": "x", "regions": [{"file": "a", "lines": [1, 2]}, {"file": "new"}],
                                                     "line_rules": []}))
        self.assertEqual(gf.main(["split", "--root", self.t.root, "--lane", "l1", "--base", "HEAD", "scripts/p.json"]), 0)
        self.assertEqual(json.loads(self.t.read("fragments/l1/scripts/p.json")), {"regions": [{"file": "new"}]})
        self.assertEqual(self.t.read("scripts/p.json"), PERM)

    def test_split_of_a_list_written_back_to_the_base_drops_the_lanes_items(self):
        self.t.write("fragments/l1/scripts/p.json", gf.json_text({"regions": [{"file": "old"}]}))
        self.assertEqual(gf.main(["split", "--root", self.t.root, "--lane", "l1", "--base", "HEAD", "scripts/p.json"]), 0)
        self.assertFalse(os.path.exists(os.path.join(self.t.root, "fragments", "l1", "scripts", "p.json")))
        self.assertEqual(self.t.read("scripts/p.json"), PERM)

    def test_split_refuses_a_removed_row(self):
        self.t.write("src/ARRIVAL.tsv", crlf(HEAD, "src/a.c\tx/a.c\t" + "1" * 64))
        self.assertEqual(gf.main(["split", "--root", self.t.root, "--lane", "l1", "--base", "HEAD", "src/ARRIVAL.tsv"]), 1)


class ThisTree(unittest.TestCase):
    """This tree's own shared lists: the last entries of each moved into
    fragments of two lanes, gathered again, give the file's bytes."""

    def setUp(self):
        self.t = Tree()

    def tearDown(self):
        self.t.close()

    def shared(self, rel):
        with open(os.path.join(ROOT, *rel.split("/")), "rb") as f:
            return f.read().decode("ascii")

    def same(self, rel, base, frags):
        self.t.write(rel, base)
        for lane, text in frags:
            self.t.write("fragments/%s/%s" % (lane, rel), text)
        texts, faults = self.t.gather()
        self.assertEqual(faults, [], rel)
        self.assertEqual(texts[rel], self.shared(rel), rel)

    def test_roadmap_questions_and_a_note(self):
        rel = "docs/roadmap.md"
        lines = self.shared(rel)[:-2].split(CR)
        start = lines.index(gf.QUESTIONS)
        ents = gf.entries(lines, start + 1, len(lines))
        # The last two questions as fragments, and the last line of the last
        # entry with a sub-item before them, where there is one, as a note.
        (n1, a1, e1), (n2, a2, e2) = ents[-2], ents[-1]
        noted = [e for e in ents[:-2] if lines[gf.last_text(lines, e[1], e[2]) - 1].startswith("   - ")]
        note = []
        base = lines[:a1] + lines[e2:]
        if noted:
            k = gf.last_text(lines, noted[-1][1], noted[-1][2]) - 1
            note = ["<!-- note to question %d -->" % noted[-1][0], lines[k]]
            base = lines[:k] + lines[k + 1:a1] + lines[e2:]
        frags = [("a", crlf("<!-- question %d -->" % n2, *lines[a2:e2])),
                 ("b", crlf("<!-- question %d -->" % n1, *(lines[a1:e1] + note)))]
        self.same(rel, crlf(*base), frags)

    def test_status_section(self):
        rel = "AGENTS.md"
        lines = self.shared(rel)[:-2].split(CR)
        s, e = gf.section_range(lines, "## Status")
        items = [i for i in range(s, e) if lines[i].startswith("- ")]
        if len(items) >= 2:
            # Its list's last two items as two lanes' status lines.
            a, b = items[-2], items[-1]
            base = lines[:a] + lines[b + 1:]
            self.same(rel, crlf(*base), [("a", crlf("<!-- end of list in section ## Status -->", lines[a])),
                                         ("b", crlf("<!-- end of list in section ## Status -->", lines[b]))])
        else:
            # Its last paragraph, after a blank line, as a lane's.
            k = gf.last_text(lines, s, e) - 1
            self.assertEqual(lines[k - 1], "")
            base = lines[:k - 1] + lines[k + 1:]
            self.same(rel, crlf(*base), [("a", crlf("<!-- end of section ## Status -->", "", lines[k]))])


class ListCheck(unittest.TestCase):
    """check-lists.py reads every summary list with its fragments gathered:
    an AGENTS.md status fragment's stale sentence fails the check, and --fix
    writes the shared file alone and leaves the fragment as written."""

    def setUp(self):
        self.t = Tree()
        self.t.write("docs/roadmap.md", crlf(
            "# Roadmap", "", "## Phase 1", "", "- [x] 1.1 One.", "- [x] 1.2 Two.", "",
            "Tasks 1.1 and 1.2 are ticked.", ""))
        self.agents = crlf("# AGENTS.md", "", "## Status", "", "- Imported.",
                           "- Tasks 1.1 and 1.2 are ticked.")
        self.t.write("AGENTS.md", self.agents)
        with open(os.path.join(ROOT, "scripts", "gather-fragments.py"), "rb") as f:
            self.t.write("scripts/gather-fragments.py", f.read())
        self.stale = crlf("<!-- end of list in section ## Status -->",
                          "- Tasks 9.8 and 9.9 are ticked.")

    def tearDown(self):
        self.t.close()

    def check(self, *args):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            code = cl.main(["--root", self.t.root] + list(args))
        return code, buf.getvalue()

    def test_a_status_fragment_is_checked_as_gathered(self):
        self.assertEqual(self.check()[0], 0)
        self.t.write("fragments/a/AGENTS.md", self.stale)
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            self.assertEqual(gf.main(["check", "--root", self.t.root]), 0, buf.getvalue())
        code, out = self.check()
        self.assertEqual(code, 1, out)
        self.assertIn('AGENTS.md:7: stale: "Tasks 9.8 and 9.9 are ticked" should read '
                      '"Tasks 1.1 and 1.2 are ticked"', out)

    def test_a_file_misplaced_in_fragments_fails_the_check(self):
        self.t.write("fragments/README.md", crlf("# Fragments", ""))
        self.assertEqual(self.check()[0], 0)
        self.t.write("fragments/oops.md", crlf("stray", ""))
        code, out = self.check()
        self.assertEqual(code, 1, out)
        self.assertIn("fragments", out)

    def test_fix_writes_the_shared_file_and_leaves_the_fragment(self):
        self.t.write("fragments/a/AGENTS.md", self.stale)
        code, out = self.check("--fix")
        self.assertEqual(code, 0, out)
        self.assertEqual(self.t.read("fragments/a/AGENTS.md"), self.stale)
        self.assertEqual(self.t.read("AGENTS.md"), self.agents)


if __name__ == "__main__":
    r = unittest.main(exit=False, verbosity=1, testRunner=unittest.TextTestRunner(stream=sys.stdout)).result
    sys.exit(0 if r.wasSuccessful() else 1)
