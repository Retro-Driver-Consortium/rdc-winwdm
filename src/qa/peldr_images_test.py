"""Host test of the MSVC build's final PELDR layout check.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'installer'))
from build_msvc import check_peldr_images  # noqa: E402
import pe_layout  # noqa: E402


class PeldrImagesTest(unittest.TestCase):
    def test_checks_only_selected_outputs(self):
        data, _ = pe_layout._shape()
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            path = out / 'W120' / 'WKW120.SYS'
            path.parent.mkdir()
            path.write_bytes(data)
            (path.parent / 'WKW1209.SYS').write_bytes(pe_layout.lay(data))

            check_peldr_images(out, {'ndis'})
            with self.assertRaisesRegex(SystemExit, r'build_msvc: .*WKW120\.SYS .*\.data file-backed'):
                check_peldr_images(out, {'w120'})

            path.write_bytes(pe_layout.lay(data))
            check_peldr_images(out, {'w120'})


if __name__ == '__main__':
    unittest.main(argv=sys.argv[:1])
