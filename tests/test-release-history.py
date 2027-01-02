"""Hold the kit's readme.txt release history to the release notes.

From 1.5 on, each release's entry in src/installer/DISK.TXT carries one item
for each item of docs/using/release-notes.md (roadmap task 7.20).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
FIRST = (1, 5)


def read(name):
    return (ROOT / name).read_bytes().decode("ascii").replace("\r\n", "\n")


def notes_items(text):
    """The first-level list items of each "## Release N.M" section."""
    found = {}
    for part in re.split(r"(?m)^## ", text)[1:]:
        head, _, body = part.partition("\n")
        match = re.fullmatch(r"Release (\d+(?:\.\d+)+)", head)
        if match:
            found[tuple(map(int, match[1].split(".")))] = re.findall(r"(?m)^- (.*)", body)
    return found


def kit_items(text):
    """The items of each version's entry in the kit's release history."""
    history = text.split(" RELEASE HISTORY\n", 1)[1]
    found, version = {}, None
    for line in history.splitlines():
        match = re.match(r"(\d+(?:\.\d+)+)(,|$)", line)
        if match:
            version = tuple(map(int, match[1].split(".")))
            found[version] = []
        elif version and line.startswith("  - "):
            found[version].append(line[4:])
        elif version and found[version] and line.startswith("    "):
            found[version][-1] += " " + line.strip()
    return found


def pending(version):
    """Releases whose history is held to the notes."""
    return version >= FIRST


class ReleaseHistory(unittest.TestCase):
    def setUp(self):
        self.notes = notes_items(read("docs/using/release-notes.md"))
        self.kit = kit_items(read("src/installer/DISK.TXT"))

    def test_every_release_is_in_both(self):
        self.assertEqual(sorted(filter(pending, self.notes)), sorted(filter(pending, self.kit)))
        self.assertIn(FIRST, self.kit)

    def test_same_number_of_items(self):
        for version in filter(pending, self.notes):
            self.assertEqual(len(self.notes[version]), len(self.kit[version]), version)

    def test_1_5_carries_the_retry_and_the_move(self):
        entry = "\n".join(self.kit[FIRST])
        for text in ("a KMDF driver whose device is present when Windows starts now runs",
                     "KITCHK /STARTREFUSED=0", "may still need unplugging and plugging in again",
                     "Setup refuses an installed v1.4"):
            self.assertIn(text, entry)

    def test_the_kit_text_fits_a_text_screen(self):
        history = read("src/installer/DISK.TXT").split(" RELEASE HISTORY\n", 1)[1]
        entries = history.split("\n1.4\n", 1)[0]
        for line in entries.splitlines():
            self.assertLessEqual(len(line), 78, line)

    def test_the_parsers_see_a_missing_item(self):
        text = read("src/installer/DISK.TXT").replace("  - Moving from v1.4:", "    Moving from v1.4:")
        self.assertNotEqual(len(kit_items(text)[FIRST]), len(self.notes[FIRST]))


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.argv.pop()
    unittest.main()
