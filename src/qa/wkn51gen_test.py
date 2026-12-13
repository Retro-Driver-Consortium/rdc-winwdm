"""Check that regeneration preserves the system import table names.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

SRC = Path(__file__).resolve().parents[1]
ROOT = SRC.parent
sys.path.insert(0, str(SRC / "ndis"))
import wkn51gen


def table_names(source, table):
    entries = source.split("Wk51System" + table + "[] = {", 1)[1].split("};", 1)[0]
    return re.findall(r'^    \{ "([^"]+)",', entries, re.MULTILINE)


sys.path.insert(0, str(SRC / "installer"))
import wkn51list
from mkdetect import image


class DetectorTests(unittest.TestCase):
    def test_binding_detectors_append_without_filling_reserved_numbers(self):
        expected = (
            "NdisClGetProtocolVcContextFromTapiCallId", "NdisMCmRequest",
            "NdisIMCancelInitializeDeviceInstance", "NdisQueryBindInstanceName",
            "NdisSetProtocolFilter", "NdisIMAssociateMiniport",
            "NdisReEnumerateProtocolBindings", "NdisGetReceivedPacket", "NdisCoAssignInstanceName",
        )
        numbers = wkn51list.detector_numbers()
        gap_names = (
            "NdisAcquireReadWriteLock", "NdisInitializeReadWriteLock",
            "NdisMSetMiniportSecondary", "NdisReleaseReadWriteLock",
        )
        self.assertEqual([numbers[i] for i in range(30, 34)],
                         [("ndis.sys", name) for name in gap_names])
        self.assertEqual(set(numbers), set(range(1, len(wkn51list.DETECTOR_IMPORTS) + 1)) |
                         set(range(70, 79)) | set(range(80, 98)))
        with tempfile.TemporaryDirectory(dir=SRC) as directory:
            output = Path(directory)
            wkn51list.generate(output)
            self.assertEqual({path.name for path in (output / "detect").iterdir()},
                             {f"WKD{i:05d}.SYS" for i in numbers})
            for i, name in enumerate(expected, 70):
                self.assertEqual(numbers[i], ("ndis.sys", name))
                self.assertEqual((output / "detect" / f"WKD{i:05d}.SYS").read_bytes(),
                                 image("ndis.sys", name))
        catalogs = ROOT / "scripts/imports/systems"

        def names(system, catalog):
            return (catalogs / system / catalog).read_text(encoding="ascii").splitlines()

        for name in expected:
            self.assertIn(name, names("w98fe", "ndis50.exp"))
            self.assertNotIn(name, names("w98fe", "ndis.exp"))
            self.assertIn(name, names("me", "ndis.exp"))
        for name in expected[:4]:
            self.assertNotIn(name, names("w98se", "ndis.exp"))
        for name in expected[4:]:
            self.assertIn(name, names("w98se", "ndis.exp"))
        self.assertNotIn("NdisCompletePnPEvent", names("w98fe", "ndis50.exp"))


class SystemTableTests(unittest.TestCase):
    def test_route_ifndef_excludes_following_arms(self):
        source = """
#ifndef WK51_ROUTE_9X
    E("Native"),
#elif defined(OTHER)
    E("RoutedElif"),
#else
#ifdef OTHER
    E("RoutedNested"),
#endif
    E("RoutedElse"),
#endif
    E("Shared"),
"""
        self.assertEqual(wkn51gen.ndis_overrides(source), {"Native", "Shared"})

    def test_regeneration_keeps_system_imports(self):
        catalogs = Path("scripts/imports/systems/w2k-rtm")
        source = Path("src/ndis/wkn51.c")
        output = Path("src/ndis/wkn51sys.c")
        carried = (ROOT / output).read_text(encoding="ascii")
        with tempfile.TemporaryDirectory(dir=SRC) as directory:
            fixture = Path(directory)
            (fixture / source.parent).mkdir(parents=True)
            shutil.copyfile(ROOT / source, fixture / source)
            shutil.copytree(ROOT / catalogs, fixture / catalogs)

            def decorations(module):
                catalog = (fixture / catalogs / (module + ".exp")).read_text(encoding="ascii")
                return {name: ("_" + name, 0) for name in catalog.splitlines()
                        if name and not name.startswith("#")}

            with patch.object(wkn51gen, "ROOT", fixture), patch.object(wkn51gen, "decorations", decorations):
                wkn51gen.generate("ndis", "usbd")
            generated = (fixture / output).read_text(encoding="ascii")

        for table in ("Ndis", "Usbd"):
            with self.subTest(table=table):
                self.assertCountEqual(table_names(generated, table), table_names(carried, table))


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
