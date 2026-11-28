"""Host check for the boot import aliases of design record 0041, section 3.2.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import sys
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
from build_msvc import Build, wkw120_alias_pairs
from mkw120sys import BOOT_EXCLUDED, read_common


class Capture:
    def weak_alias_object(self, name, aliases):
        return name, aliases


class BootAliases(unittest.TestCase):
    def test_build_aliases_target_the_boot_set(self):
        name, pairs = Build.wkw120boot_aliases(Capture())
        self.assertEqual(name, "W120/wkw120commonaliases")
        self.assertEqual(len(pairs), len(dict(pairs)))
        boot = {pair[1] for pair in read_common(SRC / "kernel" / "wkw120.common")
                if pair not in BOOT_EXCLUDED}
        for decorated, target in pairs:
            with self.subTest(symbol=decorated):
                prefix = "__imp_" if decorated.startswith("__imp_") else ""
                self.assertEqual(target, prefix + "_" + decorated[len(prefix) + 1:].split("@")[0])
                self.assertIn(target[len(prefix) + 1:], boot)
        aliases = dict(pairs)
        self.assertEqual(aliases["_ZwCreateEvent@20"], "_ZwCreateEvent")
        self.assertEqual(aliases["__imp_@KfRaiseIrql@4"], "__imp__KfRaiseIrql")
        self.assertEqual(aliases["__imp__KeInitializeEvent@12"], "__imp__KeInitializeEvent")
        self.assertEqual(aliases["__imp__PsCreateSystemThread@28"], "__imp__PsCreateSystemThread")
        self.assertEqual(aliases["__imp__PsTerminateSystemThread@4"], "__imp__PsTerminateSystemThread")

    def test_malformed_symbol_names_itself(self):
        with self.assertRaisesRegex(SystemExit, r"_KeInitializeEvent@bad"):
            wkw120_alias_pairs(("_KeInitializeEvent@bad",))


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.argv.pop()
    unittest.main()
