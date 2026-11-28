"""Host checks of shared Setup policy and platform-specific persistence.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import json
from pathlib import Path
import subprocess
import sys
from unittest import TestCase, main

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))
from gen_levels import label, policy, render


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
            "WIN98":   ("1.00", "4.1", "1.00", "",    "OGGG", "GG"),
            "WIN98SE": ("1.00", "5.0", "1.00", "5.0", "OGGG", "OG"),
            "WINME":   ("1.05", "5.0", "1.05", "5.0", "GOGG", "OG"),
            "NT3":     ("",     "3.0", "1.10", "5.1", "OOOA", "OO"),
            "NT4":     ("",     "4.0", "1.10", "5.1", "OOOA", "OO"),
            "NT4SP3":  ("",     "4.1", "1.10", "5.1", "OOOA", "OO"),
            "WIN2000": ("1.10", "5.0", "1.10", "5.0", "GGOA", "OG"),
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
        for gate, system, before, after in (
            ("WDM98", "WIN98SE", ("OGGG", "OG"), ("OGGA", "OG")),
            ("NDIS98FE", "WIN98", ("OGGG", "GG"), ("OGGG", "OG")),
            ("NDIS51", "WIN2000", ("GGOA", "OG"), ("GGOA", "OO")),
        ):
            row = self.data["systems"][system]
            state, reason = self.data["gates"][gate]
            self.assertEqual(state, "greyed")
            self.assertIn(reason, policy(self.data, row)[7:])
            self.assertEqual(policy(self.data, row)[5:7], before)
            self.data["gates"][gate][0] = "offered"
            self.assertEqual(policy(self.data, row)[5:7], after)
            for path, lines in render(self.data).items():
                self.assertNotEqual("\n".join(lines) + "\n", path.read_text(encoding="ascii"))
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
        service = (SRC / "gui/service.c").read_text(encoding="ascii")
        hostctl = (SRC / "qa/hostctl.c").read_text(encoding="ascii")
        self.assertIn('"WdmMaxLevel","NdisMaxLevel"', service)
        self.assertIn('RegSetValueExA(key,levelNames[0],0,REG_DWORD,(BYTE *)&wdmValue,4)', service)
        self.assertIn('RegSetValueExA(key,levelNames[1],0,REG_DWORD,(BYTE *)&ndisValue,4)', service)
        self.assertIn('RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &service)', hostctl)
        self.assertIn('RegSetValueEx(service,names[i],0,REG_DWORD,(BYTE *)&value,4)', hostctl)


if __name__ == "__main__":
    main(argv=sys.argv[:1])
