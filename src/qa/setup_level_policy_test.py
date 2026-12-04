"""Host checks of shared Setup policy and platform-specific persistence.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import json
from pathlib import Path
import re
import subprocess
import sys
from unittest import TestCase, main

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))
from gen_levels import label, policy, render


def storage_source(maintenance=False):
    """Compile the production writers against the C test's registry doubles."""
    pieces = (
        ("gui/service.c", r"^static const char pendingLevels\[\].*"),
        ("gui/service.c", r"^static const char \*const levelNames\[\].*"),
        ("gui/service.c", r"^BOOL WkSaveLevels\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkClearPendingLevels\(.*?^\}"),
        ("qa/hostctl.c", r"^#define HOST_KEY .*"),
        ("qa/hostctl.c", r"^static int setLevel\(.*?^\}"),
        ("qa/hostctl.c", r"^static int applySetupLevels\(.*?^\}"),
    )
    if maintenance:
        pieces = tuple(piece for piece in pieces if piece[0] == "gui/service.c")[:2] + tuple(
            ("gui/service.c", pattern) for pattern in (
                r"^static const char hostLevels\[\].*",
                r"^static LONG hostOwnership\(.*?^\}",
                r"^BOOL WkHostKeepsLevels\(.*?^\}",
                r"^static LONG openLevels\(.*?^\}",
                r"^static BOOL readLevel\(.*?^\}",
                r"^BOOL WkReadLevels\(.*?^\}",
                r"^BOOL WkChangeLevels\(.*?^\}",
            )
        )
    for path, pattern in pieces:
        source = (SRC / path).read_text(encoding="ascii")
        match = re.search(pattern, source, re.MULTILINE | (re.DOTALL if pattern.endswith(r"^\}") else 0))
        if not match:
            raise RuntimeError(f"{path}: missing production storage code for {pattern}")
        print(match.group())


class SetupPolicy(TestCase):
    def setUp(self):
        self.data = json.loads((INSTALLER / "levels.json").read_text(encoding="ascii"))
        self.desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")

    def test_generated_includes_match(self):
        subprocess.run([sys.executable, "-B", str(INSTALLER / "gen_levels.py"), "--check"], check=True)

    def test_all_systems(self):
        expected = {
            "WIN95":   ("",     "3.1", "1.00", "5.1", "OAAA", "OO"),
            "WIN95R2": ("",     "4.0", "1.00", "5.1", "OAAA", "OO"),
            "WIN98":   ("1.00", "4.1", "1.00", "",    "OGGA", "OG"),
            "WIN98SE": ("1.00", "5.0", "1.00", "5.0", "OGGA", "OO"),
            "WINME":   ("1.05", "5.0", "1.05", "5.0", "GOGA", "OO"),
            "NT3":     ("",     "3.0", "1.10", "5.1", "OOOA", "OO"),
            "NT4":     ("",     "4.0", "1.10", "5.1", "OOOA", "OO"),
            "NT4SP3":  ("",     "4.1", "1.10", "5.1", "OOOA", "OO"),
            "WIN2000": ("1.10", "5.0", "1.10", "5.0", "GGOA", "OO"),
        }
        actual = {name: policy(self.data, row)[1:7]
                  for name, row in self.data["systems"].items()}
        self.assertEqual(actual, expected)
        for wnative, nnative, wdefault, ndefault, ws, ns in actual.values():
            self.assertEqual(ws[list(self.data["wdm"]).index(wdefault)], "O")
            if ndefault:
                self.assertEqual(ns[["5.0", "5.1"].index(ndefault)], "O")
            if wnative:
                self.assertEqual(wdefault, wnative)
                self.assertEqual(ndefault or nnative, nnative)

    def test_labels_and_gates(self):
        self.assertEqual(list(self.data["wdm"].values()),
                         ["Windows 98", "Windows Me", "Windows 2000", "Windows XP"])
        self.assertEqual(list(self.data["ndis"].values()), [
            "Windows NT 3.1", "Windows for Workgroups 3.11/95",
            "Windows NT 4.0/95 OSR2", "Windows NT 4.0 SP3/98",
            "Windows 98 SE/Me/2000", "Windows XP"])
        self.assertEqual(label(self.data, "ndis", "5.1"), "NDIS 5.1 (Windows XP)")
        for gate, system, state, changed, before, after in (
            ("WDM98", "WIN98SE", "offered", "greyed", ("OGGA", "OO"), ("OGGG", "OO")),
            ("NDIS98FE", "WIN98", "offered", "greyed", ("OGGA", "OG"), ("OGGA", "GG")),
            ("NDIS51", "WIN2000", "offered", "greyed", ("GGOA", "OO"), ("GGOA", "OG")),
        ):
            row = self.data["systems"][system]
            current, reason = self.data["gates"][gate]
            self.assertEqual(current, state)
            if state == "greyed":
                self.assertIn(reason, policy(self.data, row)[7:])
            else:
                self.assertEqual(policy(self.data, row)[7 if gate == "WDM98" else 8], "")
            self.assertEqual(policy(self.data, row)[5:7], before)
            self.data["gates"][gate][0] = changed
            self.assertEqual(policy(self.data, row)[5:7], after)
            if changed == "greyed":
                self.assertIn(reason, policy(self.data, row)[7:])
            for path, lines in render(self.data).items():
                self.assertNotEqual("\n".join(lines) + "\n", path.read_text(encoding="ascii"))
            if gate == "NDIS51":
                for system in ("WIN98SE", "WINME"):
                    row_9x = self.data["systems"][system]
                    greyed = policy(self.data, row_9x)
                    self.assertEqual((greyed[6], greyed[8]), ("OG", reason))
                    self.data["gates"][gate][0] = state
                    offered = policy(self.data, row_9x)
                    self.assertEqual((offered[6], offered[8]),
                                     ("OO", self.data["ndis51_9x_setup_reason"]))
                    self.data["gates"][gate][0] = changed
            self.data["gates"][gate][0] = state

    def test_settings_and_native_skip(self):
        base = self.desktop.split('Section "-WINWDM base"')[1].split("SectionEnd")[0]
        self.assertIn('Call PlanNativeAddon\n  ${If} $NativeWdm != ""\n'
                      '  ${AndIf} $NativeAddon != 1\n    Return', base)
        self.assertLess(base.index("Return"), base.index("SetOutPath"))
        self.assertIn('WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue', base)
        self.assertIn('WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $NdisValue', self.desktop)
        self.assertIn(r'WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel" "$Target"', base)
        self.assertIn(r'WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"', self.desktop)
        self.assertNotIn('W130.', self.desktop)


if __name__ == "__main__":
    if sys.argv[1:] == ["--storage-source"]:
        storage_source()
    elif sys.argv[1:] == ["--maintenance-source"]:
        storage_source(maintenance=True)
    else:
        main(argv=sys.argv[:1])
