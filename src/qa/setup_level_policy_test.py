"""Host checks of shared Setup policy and platform-specific persistence.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from unittest import TestCase, main

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))
from check_nsis import ndis51_record_removal, ndis51_source, supplement2000_source
from gen_levels import label, policy, render


def storage_source(maintenance=False):
    """Compile the production writers against the C test's registry doubles."""
    pieces = (
        ("gui/service.c", r"^static const char pendingLevels\[\].*"),
        ("gui/service.c", r"^static const char \*const levelNames\[\].*"),
        ("gui/service.c", r"^BOOL WkApproximateChoice\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkKeepSetupRecord\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkSaveLevels\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkClearPendingLevels\(.*?^\}"),
        ("qa/hostctl.c", r"^#define HOST_KEY .*"),
        ("qa/hostctl_lib.h", r"^static int HcHostDriversApply\(.*?^\}"),
        ("qa/hostctl.c", r"^static int setLevel\(.*?^\}"),
        ("qa/hostctl.c", r"^static int applySetupLevels\(.*?^\}"),
    )
    if maintenance:
        pieces = tuple(piece for piece in pieces if piece[0] == "gui/service.c")[:2] + tuple(
            ("gui/service.c", pattern) for pattern in (
                r"^static const char hostLevels\[\].*",
                r"^static LONG hostOwnership\(.*?^\}",
                r"^static BOOL readLevel\(.*?^\}",
                r"^static BOOL restoreLevel\(.*?^\}",
                r"^BOOL WkHostKeepsLevels\(.*?^\}",
                r"^static LONG openLevels\(.*?^\}",
                r"^BOOL WkReadLevels\(.*?^\}",
                r"^BOOL WkChangeLevels\(.*?^\}",
                r"^BOOL WkRemoveNdis6Levels\(.*?^\}",
                r"^static BOOL clearSetupValue\(.*?^\}",
                r"^BOOL WkClearSetupChoice\(.*?^\}",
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

    def test_generator_refuses_an_altered_copy(self):
        with TemporaryDirectory() as directory:
            installer = Path(directory) / "installer"
            gui = Path(directory) / "gui"
            installer.mkdir()
            gui.mkdir()
            for original in (INSTALLER / "gen_levels.py", INSTALLER / "levels.json"):
                (installer / original.name).write_bytes(original.read_bytes())
            for original in render(self.data):
                parent = gui if original.suffix == ".h" else installer
                candidate = parent / original.name
                candidate.write_bytes(original.read_bytes())
            command = [sys.executable, "-B", str(installer / "gen_levels.py"), "--check"]
            subprocess.run(command, check=True)
            for candidate, value in ((gui / "setup_level_data.h", b"0x600"),
                                     (installer / "setup_level_data.nsh", b"0x614")):
                original = candidate.read_bytes()
                candidate.write_bytes(original.replace(value, b"0x999", 1))
                check = subprocess.run(command, capture_output=True, text=True)
                self.assertEqual(check.returncode, 1)
                self.assertIn(candidate.name, check.stderr)
                candidate.write_bytes(original)

    def test_all_systems(self):
        expected = {
            "WIN95":   ("",     "3.1", "1.00", "5.1", "OAAAA", "OOO"),
            "WIN95R2": ("",     "4.0", "1.00", "5.1", "OAAAA", "OOO"),
            "WIN98":   ("1.00", "4.1", "1.00", "",    "OGGAA", "OGG"),
            "WIN98SE": ("1.00", "5.0", "1.00", "5.0", "OGGAA", "OOG"),
            "WINME":   ("1.05", "5.0", "1.05", "5.0", "GOGAA", "OOG"),
            "NT3":     ("",     "3.0", "1.10", "5.1", "OOOAA", "OOO"),
            "NT4":     ("",     "4.0", "1.10", "5.1", "OOOAA", "OOO"),
            "NT4SP3":  ("",     "4.1", "1.10", "5.1", "OOOAA", "OOO"),
            "WIN2000": ("1.10", "5.0", "1.10", "5.0", "GGOAA", "OOG"),
            "WINXP": ("1.20", "5.1", "1.20", "5.1", "GGGOA", "GOG"),
            "WIN2003": ("1.30", "5.2", "1.20", "", "GGGOA", "GGG"),
            "WINVISTA": ("6.00", "6.0/6.1", "1.20", "", "GGGOA", "GGG"),
        }
        actual = {name: policy(self.data, row)[1:7]
                  for name, row in self.data["systems"].items()}
        self.assertEqual(actual, expected)
        for name, (wnative, nnative, wdefault, ndefault, ws, ns) in actual.items():
            self.assertEqual(ws[list(self.data["wdm"]).index(wdefault)], "O")
            if ndefault:
                self.assertEqual(ns[["5.0", "5.1"].index(ndefault)], "O")
            if wnative:
                if name in ("WIN2003", "WINVISTA"):
                    self.assertEqual((wdefault, ndefault, ns), ("1.20", "", "GGG"))
                else:
                    self.assertEqual(wdefault, wnative)
                    self.assertEqual(ndefault or nnative, nnative)

    def test_labels_and_gates(self):
        self.assertEqual(list(self.data["wdm"].values()),
                         ["Windows 98", "Windows Me", "Windows 2000", "Windows XP", "Windows 7"])
        self.assertEqual(list(self.data["ndis"].values()), [
            "Windows NT 3.1", "Windows for Workgroups 3.11/95",
            "Windows NT 4.0/95 OSR2", "Windows NT 4.0 SP3/98",
            "Windows 98 SE/Me/2000", "Windows XP", "Windows 7"])
        self.assertEqual(label(self.data, "ndis", "5.1"), "NDIS 5.1 (Windows XP)")
        # Design record 0117: the NDIS 6.20 choice and its version word.
        self.assertEqual(label(self.data, "ndis", "6.20"), "NDIS 6.20 (Windows 7)")
        self.assertIn('    {0x614, "6.20", "NDIS 6.20 (Windows 7)"},',
                      render(self.data)[INSTALLER / "../gui/setup_level_data.h"])
        self.assertIn('  !insertmacro ${action} Ndis 2 "6.20" 0x614 "NDIS 6.20 (Windows 7)"',
                      render(self.data)[INSTALLER / "setup_level_data.nsh"])
        for system, row in self.data["systems"].items():
            offered = system in ("WIN95", "WIN95R2", "NT3", "NT4", "NT4SP3")
            self.assertEqual(policy(self.data, row)[6][2], "O" if offered else "G", system)
        for gate, system, state, changed, before, after in (
            ("WDM98", "WIN98SE", "offered", "greyed", ("OGGAA", "OOG"), ("OGGGA", "OOG")),
            ("NDIS98FE", "WIN98", "offered", "greyed", ("OGGAA", "OGG"), ("OGGAA", "GGG")),
            ("NDIS51", "WIN2000", "offered", "greyed", ("GGOAA", "OOG"), ("GGOAA", "OGG")),
            ("NDIS620", "NT4", "offered", "greyed", ("OOOAA", "OOO"), ("OOOAA", "OOG")),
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
                    self.assertEqual((greyed[6], greyed[8]), ("OGG", reason))
                    self.data["gates"][gate][0] = state
                    offered = policy(self.data, row_9x)
                    self.assertEqual((offered[6], offered[8]),
                                     ("OOG", self.data["ndis51_9x_setup_reason"]))
                    self.data["gates"][gate][0] = changed
            self.data["gates"][gate][0] = state

    def test_9x_wdm_option_labels(self):
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        init = self.desktop.split("Function .onInit\n")[1].split("FunctionEnd")[0]
        systems = init.split("  Call DetectLevelSystem\n")[1].split(
            "    StrCpy $Wdm9x 1\n")[0]
        self.assertEqual(re.findall(r'\$LevelSystem == "(\w+)"', systems),
                         ["WIN95", "WIN95R2", "WIN98", "WIN98SE", "WINME"])
        self.assertIn("${If} $Wdm9x == 1\n    Call CreateWdm9xChoice\n"
                      "  ${Else}\n    !insertmacro WdmLevels LevelRadio", levels)

        choice = levels.split("Function CreateWdm9xChoice\n")[1].split("FunctionEnd")[0]
        labels = choice.split("  Pop $Wdm0\n")[1].split("  ${If} $Approximate == 2")[0]
        self.assertIn(
            '  ${If} $NativeWdm == ""\n'
            '    StrCpy $0 "Report WDM 1.20 (approximate)"\n'
            '    StrCpy $1 "Report WDM 6.00 (approximate)"\n'
            '  ${Else}\n'
            '    StrCpy $0 "Add WDM 1.20 services (approximate)"\n'
            '    StrCpy $1 "Add WDM 6.00 services (approximate)"\n'
            '  ${EndIf}\n', labels)
        for register, button in (("0", "1"), ("1", "2")):
            self.assertRegex(labels,
                             rf'\${{NSD_CreateRadioButton}} [^\n]+ "\${register}"\n  Pop \$Wdm{button}\n')
        components = self.desktop.split("Function ConfigureLevelComponents\n")[1].split("FunctionEnd")[0]
        self.assertIn('  SectionSetText ${SecWdm120} ""\n  SectionSetFlags ${SecWdm120} 0', components)

    def test_98_and_me_wdm_explanation_keeps_native_level(self):
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        choice = levels.split("Function CreateWdm9xChoice\n")[1].split("FunctionEnd")[0]
        self.assertRegex(
            choice,
            r"(?m)^!endif\n  \${EndIf}\n"
            r'  \${If} \$NativeWdm != ""\n'
            r'    StrCpy \$2 "\$2 On Windows 98 and Me both choices keep the system\'s WDM level\."\n'
            r'  \${EndIf}\n  \${NSD_CreateLabel} [^\n]+\.\$2"$')

    def test_ndis51_adoption_note(self):
        self.assertIn("HOSTCTL ndis51 adopt NNNN", self.data["ndis51_9x_setup_reason"])
        self.assertNotIn("ndis51 version", self.data["ndis51_9x_setup_reason"])
        self.assertNotIn("ndis51 version", self.desktop)

    def test_ndis51_machine_report_key(self):
        report_key = r"System\CurrentControlSet\Control\WdmKit"
        self.assertIn("HKLM\\" + report_key + r"\Ndis51ReportVersion",
                      self.data["gate_requirements"]["NDIS51"])
        self.assertIn(f'!define N51REPORTKEY "{report_key}"', self.desktop)

    def test_no_ndis_report_in_software_hive(self):
        # WinMM registration and the WDM 1.20 lock own their existing paths.
        # No other installer reference may reintroduce the old NDIS location.
        allowed = {
            ("desktop.nsi", r'!define W120MARK "Software\WdmKit\Wdm120Busy"'),
            ("desktop.nsi", r'!define W120STALE "If none is running, delete the key HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy with the registry editor, then try again."'),
            ("desktop.nsi", r'!define W120BUSY "Setup could not take away its mark for the WDM 1.20 stubs, the key HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy. Until it is deleted with the registry editor, HOSTCTL wdm120 adopt and release refuse and removing the kit stops."'),
            ("desktop.nsi", r'    DeleteRegKey /ifempty HKLM "Software\WdmKit"'),
            ("check_nsis.py", """                'StrCmp $Wdm120Held "1" 0 +4', unmark, 'DeleteRegKey /ifempty HKLM "Software\\\\WdmKit"',"""),
            ("winmm95.nsh", r'!define WINMM95 "Software\WdmKit\Winmm95"'),
        }
        for path in INSTALLER.rglob("*"):
            if not path.is_file() or "__pycache__" in path.parts:
                continue
            for number, raw in enumerate(path.read_bytes().splitlines(), 1):
                if rb"software\wdmkit" in raw.lower().replace(rb"\\", b"\\"):
                    self.assertIn((path.relative_to(INSTALLER).as_posix(), raw.decode("ascii")),
                                  allowed, f"{path.name}:{number}")

    def test_ndis51_setup_messages(self):
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        self.assertIn('"Service to adopt (optional):"', levels)
        for message in (
            "Restart Windows to apply the selected reporting level.",
            "Setup could not save the selected NDIS reporting level.",
            "Setup saved the selected NDIS reporting level. The recorded adapter's override could not be cleared. Run Setup again to retry.",
            "The NDIS registry settings could not be removed. The installation record was kept. Remove the kit again to retry.",
            "The NDIS 5.1 boot registration (WKN51) could not be read or removed. Nothing was deleted from WKN51 and the installation record was kept. Restart Windows, then remove the kit again.",
            "Setup could not identify this as a supported installation of RDC WinWDM. Use its original uninstaller before running Setup again.",
        ):
            self.assertIn(message + '" /SD IDOK', self.desktop)

    def test_uninstall_clears_both_approximate_values_under_the_mark(self):
        self.assertEqual(supplement2000_source(self.desktop), [])
        start = self.desktop.index('    wdm120_scan_done:\n')
        prefix, uninstall = self.desktop[:start], self.desktop[start:]
        for command in ('StrCpy $Wdm600Level 0', 'Call un.WdmNtPublish', 'IfErrors wdm120_delete_kept'):
            with self.subTest(command=command):
                mutated = prefix + uninstall.replace(f'    {command}\n', '', 1)
                self.assertNotEqual(mutated, self.desktop)
                self.assertIn("the uninstaller does not clear both WdmApproximate copies under the mark",
                              supplement2000_source(mutated))

    def test_uninstall_reads_and_checks_placed_stubs_before_deleting_the_record(self):
        section = re.search(r'^Section "Uninstall"$(.*?)^SectionEnd$', self.desktop, re.M | re.S)[1]
        # RemoveKitRecords deletes the NDIS marks before its /ifempty key delete.
        removal = ndis51_record_removal(section)
        self.assertIsNotNone(removal)
        self.assertEqual(removal[0].strip(), '!insertmacro RemoveKitRecords')
        records = re.search(r'^!macro RemoveKitRecords$(.*?)^!macroend$', self.desktop, re.M | re.S)[1]
        marks = re.search(r'^!macro ReadNdis51Placed value placed$(.*?)^!macroend$', self.desktop, re.M | re.S)[1]
        self.assertIn('!insertmacro ReadNdis51Report "${ARP}" "${value}"', marks)
        self.assertIn('${If} $2 != 2\n    ${If} $2 != 0\n    ${OrIf} $0 != 1', marks)
        self.assertRegex(marks, r'MessageBox .*\$\{value\}.*\n\s*SetErrorLevel 2\n\s*Abort')
        for mark, var, names in (
            ("Ndis51", "Ndis51Installed", ("WKN51.SYS", "WKN51U.SYS")),
            ("Ndis51K", "Ndis51KPlaced", ("WKN51K.SYS",)),
        ):
            read = section.index(f'!insertmacro ReadNdis51Placed "{mark}" ${var}')
            guard = f'${{If}} ${var} == 1\n'
            deletes = "".join(f'    !insertmacro RemoveNdis51Stub {name} ndis51_stub_kept\n' for name in names)
            block = section.index(guard + deletes + '  ${EndIf}')
            self.assertIn(f'DeleteRegValue HKLM "${{ARP}}" "{mark}"', records)
            self.assertLess(records.index(f'"{mark}"'), records.index('DeleteRegKey /ifempty HKLM "${ARP}"'))
            self.assertLess(read, section.index("GetTempFileName"))
            self.assertLess(read, block)
            self.assertLess(block, removal.start())
        after = [line.strip() for line in section[removal.end():].splitlines()
                 if line.strip() and not line.strip().startswith(";")]
        # The 9x log cleanup (record 0093, section 6) deletes the key and then
        # opens it only to learn that it is gone; it reads nothing from it.
        # Exactly those whole lines, once, opening the 9x block.
        probe = ['${IfNot} ${IsNT}', 'DeleteRegKey HKLM "${ARP}\\Diagnostics"', 'DeleteRegKey HKLM "${ARP}"',
                 "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${ARP}\", i 0, i 0x20019, *i .r3) i .r2'"]
        starts = [i for i in range(len(after)) if after[i:i + len(probe)] == probe]
        self.assertEqual(len(starts), 1)
        del after[starts[0] + 1:starts[0] + len(probe)]
        self.assertNotIn('${ARP}', "\n".join(after))
        remove = re.search(r'^!macro RemoveNdis51Stub name failure$(.*?)^!macroend$', self.desktop, re.M | re.S)[1]
        self.assertIn('Delete /REBOOTOK "$0"', remove)
        self.assertIn('StrCmp $2 2 0 ${failure}', remove)
        self.assertIn("MoveFileExA(t r0, p 0, i 4) i .r1'\n    StrCmp $1 0 ${failure}", remove)
        self.assertRegex(section, r'ndis51_stub_kept:\s*;[^\n]*\n\s*MessageBox .*\n\s*SetErrorLevel 2\n\s*Abort')

    def test_uninstall_keeps_kit_for_miniport_that_cannot_load_natively(self):
        section = re.search(r'^Section "Uninstall"$(.*?)^SectionEnd$', self.desktop, re.M | re.S)[1]
        native = section.index(r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 native "$4"' $1""")
        # The one uninstall transaction (record 0044) checks native loading
        # again under its lock, releases and scans.
        release = section.index(r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 transact uninstall' $1""")
        scan = section.index("ndis51_uninstall_done:", release)
        self.assertEqual(section.index("ExecWait "), native)
        self.assertLess(native, release)
        self.assertLess(release, scan)
        self.assertLess(scan, section.index("wdm120 mark"))
        self.assertLess(scan, section.index(r'\WPA\UNINST.EXE'))
        self.assertNotIn("WKN51NAT.TXT", self.desktop)
        self.assertIn('GetTempFileName $4 "$TEMP"\n      IfErrors ndis51_native_unread', section[:native])
        self.assertIn('FileOpen $3 "$4" r', section[native:release])
        self.assertEqual(re.findall(r"^\s*Delete\s+(.*)$", section[:scan], re.M), ['"$4"', '"$4"'])
        self.assertNotRegex(section[:scan], r'(?m)^\s*(?:DeleteReg\w*|RMDir|Rename|WriteReg\w*) ')
        done = section.index("ndis51_native_done:", native)
        block = section[native:done]
        self.assertIn("IfErrors ndis51_native_keep\n      StrCmp $1 0 ndis51_native_done", block)
        keep = block[block.index("ndis51_native_keep:"):]
        self.assertRegex(keep, r'SetErrorLevel 2\n\s*Abort')
        self.assertIn("would stop Windows at the next start (STOP c0000263)", keep)
        late = section[release:scan]
        self.assertLess(late.index("StrCmp $1 8 ndis51_native_late\n"), late.index("Goto ndis51_keep"))
        self.assertLess(late.index("StrCmp $1 9 ndis51_native_late_unread"), late.index("Goto ndis51_keep"))
        unread = late[late.index("ndis51_native_late_unread:"):late.index("ndis51_keep:")]
        self.assertIn(r"Run HOST\HOSTCTL.EXE ndis51 native for the reason", unread)
        self.assertNotIn("STOP c0000263", unread)
        self.assertRegex(unread, r'SetErrorLevel 2\n\s*Abort')
        hostctl = (SRC / "qa" / "hostctl.c").read_text(encoding="ascii")
        self.assertIn('!stricmp(argv[2], "native")) return ndis51Native(argc == 4 ? argv[3] : NULL);', hostctl)
        self.assertIn("cannot load on this Windows without the kit: released, it would stop", hostctl)
        ndis51 = hostctl.split("static int ndis51(int argc, char **argv)", 1)[1].split("\n}", 1)[0]
        self.assertLess(ndis51.index("ndis51NativeRelease(argv[3])"),
                        ndis51.index("adoptionApply(&HcNdis51Desc, argv[3], release, win2000);"))

    def test_ndis51_source_checker_rejects_unchecked_removal(self):
        self.assertEqual(ndis51_source(self.desktop), [])
        section = self.desktop.index('Section "Uninstall"')
        source, uninstall = self.desktop[:section], self.desktop[section:]
        mutations = (
            self.desktop.replace('GetTempFileName $4 "$TEMP"', r'StrCpy $4 "$TEMP\WKN51NAT.TXT"'),
            source + uninstall.replace('      IfErrors ndis51_native_unread\n',
                                       '      IfErrors ndis51_native_unread\n      Delete "$INSTDIR\\INFO.EXE"\n', 1),
            self.desktop.replace('    StrCmp $1 0 ${failure}\n    SetRebootFlag true', '    SetRebootFlag true', 1),
            self.desktop.replace('      ${If} $0 == 0\n        System::Call',
                                 r'      Delete "$SYSDIR\drivers\WKN51K.SYS"' + '\n      ${If} $0 == 0\n        System::Call', 1),
        )
        for number, mutated in enumerate(mutations, 1):
            with self.subTest(number=number):
                self.assertNotEqual(mutated, self.desktop)
                self.assertTrue(ndis51_source(mutated))
        macro = re.search(r'^!macro RemoveKitRecords$(.*?)^!macroend$', self.desktop, re.M | re.S)
        body = macro[1]
        final = '  DeleteRegKey /ifempty HKLM "${ARP}"\n'
        self.assertIn(final, body)
        inside = [("final key delete removed", final, ""),
                  ("key delete made unconditional", final, '  DeleteRegKey HKLM "${ARP}"\n')]
        for mark in ("Ndis51", "Ndis51K", "Ndis51Vxd", "Ndis51Service"):
            line = f'  DeleteRegValue HKLM "${{ARP}}" "{mark}"\n'
            self.assertIn(line, body)
            inside.append((f"{mark} deletion removed", line, ""))
        inside.append(("unconditional delete before the values", '!ifdef WITH_NDIS\n',
                       '  DeleteRegKey HKLM "${ARP}"\n!ifdef WITH_NDIS\n'))
        inside.append(("second key delete of another key", final,
                       '  DeleteRegKey /ifempty HKLM "Software\\Other"\n' + final))
        inside.append(("values under an inactive guard", '!ifdef WITH_NDIS\n', '!ifdef WITH_NDIS_OFF\n'))
        for comment in ('; note \\\n', '# note \\\n'):
            first = '  DeleteRegValue HKLM "${ARP}" "Ndis51"\n'
            inside.append((f"continued comment {comment[0]} before an ownership delete", first, comment + first))
            inside.append((f"continued comment {comment[0]} before the final key delete", final, comment + final))
        inside.append(("labelled extra key delete", final,
                       '  extra_delete: DeleteRegKey HKLM "${ARP}"\n' + final))
        inside.append(("labelled value delete", final, '  skip_it:\n' + final))
        for label, old, new in inside:
            with self.subTest(inside=label):
                mutated = self.desktop.replace(macro[0], macro[0].replace(old, new, 1))
                self.assertNotEqual(mutated, self.desktop)
                self.assertTrue(ndis51_source(mutated))
        with self.subTest(inside="values under a skipped macro conditional"):
            skipped = macro[0].replace('!ifdef WITH_NDIS\n', '!ifmacrondef RemoveKitDisplay\n!ifdef WITH_NDIS\n', 1)
            skipped = skipped.replace('!endif\n', '!endif\n!endif\n', 1)
            mutated = self.desktop.replace(macro[0], skipped)
            self.assertNotEqual(mutated, self.desktop)
            self.assertEqual(skipped.count('!endif'), macro[0].count('!endif') + 1)
            self.assertTrue(ndis51_source(mutated))
        record_removals = (
            'DeleteRegKey HKLM "${ARP}"',
            'DeleteRegKey /ifempty HKLM "${ARP}"',
            *(f'DeleteRegValue HKLM "${{ARP}}" "{mark}"'
              for mark in ("Ndis51", "Ndis51K", "Ndis51Vxd", "Ndis51Service")),
        )
        label = '  ndis51_registry_done:'
        self.assertIn(label, uninstall)
        for command in record_removals:
            with self.subTest(command=command):
                mutated = source + uninstall.replace(label, f'  {command}\n{label}', 1)
                self.assertTrue(ndis51_source(mutated))

    def test_v12_leftover_wkn51k(self):
        section = re.search(r'^Section /o "NDIS layer \(optional\)" SecNdis$(.*?)^SectionEnd$',
                            self.desktop, re.M | re.S)[1]
        ask = section.index(r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 oldstub' $0""")
        refuse = section.index("WKN51.SYS, WKN51U.SYS or WKN51K.SYS is already in the system's DRIVERS folder.")
        self.assertLess(ask, refuse)
        block = section[ask:refuse]
        self.assertNotRegex(section, r'(?m)^\s*Delete(?: /REBOOTOK)? "\$SYSDIR\\drivers\\WKN51K\.SYS"')
        verified = block.index(r'GetFileAttributesA(t "$SYSDIR\drivers\WKN51K.SYS")')
        self.assertLess(block.index("${If} $0 == 0"), verified)
        self.assertLess(verified, block.index("it was deleted so that this kit's can be placed"))
        self.assertIn('${ElseIf} $0 == 4\n        ndis51_oldstub_kept:', block)
        self.assertIn('could not be deleted."\n        Goto ndis51_stub_collision', block)
        guard = section[section.rindex("${If} ", 0, ask):ask]
        self.assertIn(r'${If} ${FileExists} "$SYSDIR\drivers\WKN51K.SYS"', guard)
        self.assertIn(r'${AndIfNot} ${FileExists} "$SYSDIR\drivers\WKN51.SYS"', guard)
        self.assertIn(r'${AndIfNot} ${FileExists} "$SYSDIR\drivers\WKN51U.SYS"', guard)
        self.assertLess(refuse, section.index(r'Rename "$INSTDIR\NDIS\WKN51K.TMP" "$SYSDIR\drivers\WKN51K.SYS"'))
        hostctl = (SRC / "qa" / "hostctl.c").read_text(encoding="ascii")
        self.assertIn('!stricmp(argv[2], "oldstub")) return ndis51OldStub();', hostctl)
        oldstub = hostctl.split("static int ndis51OldStub(void)", 1)[1].split("\n}", 1)[0]
        self.assertIn('CreateFile(path, GENERIC_READ | DELETE, FILE_SHARE_READ,', oldstub)
        markers = ('HcOldStubImage(data, size)', 'if (result == HC_OLDSTUB_V12)',
                   'GetProcAddress(ntdll, "NtSetInformationFile")', 'setFileInfo(file,',
                   'if (status != 0) result = HC_OLDSTUB_DELETE_FAILED;', 'CloseHandle(file)',
                   'GetFileAttributes(path)', 'GetLastError() != ERROR_FILE_NOT_FOUND')
        offsets = [oldstub.index(marker) for marker in markers]
        self.assertEqual(offsets, sorted(offsets))

    def test_microsoft_kmdf_on_nt4_selects_wdm_600(self):
        if sys.argv[1:] == ["--source-only"]:
            self.skipTest("source-only mode")
        makensis = shutil.which("makensis")
        if os.name != "nt" or not makensis:
            self.skipTest("silent Setup cases need Windows and makensis")
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")

        def function(body, name):
            return re.search(rf"(?ms)^Function {re.escape(name)}\n.*?^FunctionEnd\n", body).group()

        functions = "".join(function(levels, name) for name in
                            ("ReadLevelSwitches", "ApplyWdmRequest", "ResolveLevels", "InvalidLevels"))
        functions += function(kmdf, "KmdfUpdateLevel600")
        installed = function(kmdf, "KmdfReadInstalled")
        for value in ("KmdfOwnSetup", "KmdfVersion", "KmdfSetupPending", "KmdfHelperWritten", "Kmdf98Setup"):
            installed, count = re.subn(
                rf'ReadRegStr (\$\w+) HKLM "\$\{{ARP\}}" "{value}"',
                rf'ReadINIStr \1 "$EXEDIR\\case.ini" "test" "{value}"', installed)
            self.assertEqual(count, 2 if value == "KmdfVersion" else 1)
        functions += installed

        # Execute the host-settings branch of the base section. Redirect the
        # registry writes to a scratch INI and leave the branches intact.
        write = self.desktop.split("      ; WDM 6.00 is the host's own approximate level:", 1)[1]
        write = write.split("      ${If} $Target == \"6.00\"\n      ${AndIf} $HostMade != \"1\"", 1)[0]
        write = write.split("\n", 1)[1]
        write, count = re.subn(
            r'WriteRegDWORD HKLM "\$\{HOSTKEY\}" "([^"]+)" (\S+)',
            r'WriteINIStr "$EXEDIR\\host.ini" "host" "\1" "\2"', write)
        self.assertEqual(count, 3)

        program = r"""Unicode false
Name "KMDF WDM level policy test"
OutFile "kmdf-levels.exe"
RequestExecutionLevel user
!include "LogicLib.nsh"
!include "Sections.nsh"
!include "FileFunc.nsh"
!addincludedir "@INSTALLER@"
!include "setup_levels.nsh"
!include "setup_cmdline.nsh"
Var HostMade
Var BaseOperation
Var RepairInstall
Var KmdfInstalled
Var KmdfLevelVersion
Var KmdfOwnRecord
Var KmdfMsAvail
Var KmdfRequested
Var KmdfOwnArch
; The 98 SE and Me own KMDF record (record 0146).
Var Kmdf98Record
Var KmdfAvail
Section /o "KMDF" SecKmdf
SectionEnd
@FUNCTIONS@
Function AppendSetupLog
  Pop $0
  FileOpen $1 "$EXEDIR\failure.log" a
  FileWrite $1 "$0$\r$\n"
  FileClose $1
FunctionEnd
Function .onInit
  ReadINIStr $LevelSystem "$EXEDIR\case.ini" "test" "system"
  ReadINIStr $Maintenance "$EXEDIR\case.ini" "test" "maintenance"
  ReadINIStr $CurrentWdm "$EXEDIR\case.ini" "test" "current"
  ReadINIStr $KmdfRequested "$EXEDIR\case.ini" "test" "requested"
  ReadINIStr $RepairInstall "$EXEDIR\case.ini" "test" "repair"
  StrCpy $KmdfMsAvail 1
  StrCpy $KmdfNeedsLevel600 0
  !insertmacro LoadLevelPolicy
  StrCpy $Target $DefaultWdm
  StrCpy $NdisLevel $DefaultNdis
  ${If} $Maintenance == 1
    StrCpy $Target $CurrentWdm
    ${If} $CurrentWdm == "6.00"
      StrCpy $CurrentApproximate 1
    ${EndIf}
  ${EndIf}
  Call ReadLevelSwitches
  Call ApplyWdmRequest
  Call KmdfReadInstalled
  Call ResolveLevels
  ${If} $KmdfRequested != ""
    !insertmacro SelectSection ${SecKmdf}
  ${EndIf}
  Call KmdfUpdateLevel600
  Call ResolveLevels
FunctionEnd
Section "-write"
  ReadINIStr $0 "$EXEDIR\case.ini" "test" "page"
  ${If} $0 != ""
    StrCpy $Target $0
    StrCpy $WdmLevelPageChoice 1
    Call ResolveLevels
  ${EndIf}
  StrCpy $HostMade 1
  ClearErrors
@WRITE@
  SetErrorLevel 0
  Return
  rollback:
  SetErrorLevel 3
SectionEnd
""".replace("@INSTALLER@", str(INSTALLER)).replace("@FUNCTIONS@", functions).replace("@WRITE@", write)
        build = SRC / "build"
        build.mkdir(exist_ok=True)
        with TemporaryDirectory(prefix="kmdf-levels-", dir=build) as directory:
            scratch = Path(directory)
            environment = dict(os.environ, TEMP=directory, TMP=directory)
            (scratch / "kmdf-levels.nsi").write_text(program, encoding="ascii")
            subprocess.run([makensis, "/V2", "kmdf-levels.nsi"],
                           cwd=scratch, env=environment, check=True, creationflags=subprocess.CREATE_NO_WINDOW)
            if sys.argv[1:] == ["--compile-only"]:
                self.skipTest("NSIS installer compiled in compile-only mode")

            remove = "Remove Microsoft's KMDF before choosing a WDM level below 6.00."
            cases = (
                ("NT4", "", "", "1.9", "", "", None),
                ("NT4SP3", "", "", "1.11", "", "/WDM=6.00", None),
                ("NT4", "", "", "1.9", "", "/WDM=1.10", "Microsoft's KMDF route needs WDM 6.00"),
                ("NT4", "1.10", "", "1.9", "", "", "Run HOSTCTL wdm120 600"),
                ("NT4", "6.00", "", "1.9", "", "", None),
                ("NT4", "", "", "1.9", "1.10", "", "Microsoft's KMDF route needs WDM 6.00"),
                ("NT4", "6.00", "1.9", "", "", "/WDM=1.10", remove),
                ("NT4", "6.00", "1.11", "", "", "/WDM=1.20", remove),
                ("NT3", "6.00", "1.11", "", "", "/WDM=1.10", remove),
                ("NT4", "6.00", "1.9", "", "1.10", "", remove),
                ("NT4", "6.00", "1.11", "", "", "/WDM=6.00", None),
                ("NT4", "", "1.9", "", "", "/WDM=1.10", remove),
                ("NT4", "", "1.9", "", "", "", None),
            )
            for system, current, installed, requested, page, switch, reason in cases:
                with self.subTest(system=system, current=current, installed=installed,
                                  requested=requested, page=page, switch=switch):
                    (scratch / "case.ini").write_text(
                        f"[test]\nsystem={system}\nmaintenance={int(bool(current))}\n"
                        f"current={current}\nKmdfVersion={installed}\nrequested={requested}\npage={page}\n"
                        f"repair={int(bool(installed) and not current) or ''}\n",
                        encoding="ascii")
                    log = scratch / "failure.log"
                    host = scratch / "host.ini"
                    log.unlink(missing_ok=True)
                    host.unlink(missing_ok=True)
                    command = [str(scratch / "kmdf-levels.exe"), "/S"]
                    if switch:
                        command.append(switch)
                    run = subprocess.run(command, cwd=scratch, env=environment, timeout=15)
                    if reason:
                        self.assertEqual(run.returncode, 2)
                        self.assertIn(reason, log.read_text(encoding="ascii"))
                        self.assertFalse(host.exists())
                    else:
                        self.assertEqual(run.returncode, 0)
                        self.assertEqual(host.read_text(encoding="ascii").splitlines(),
                                         ["[host]", "WdmApproximate=2"])
                        self.assertFalse(log.exists())

    def test_invalid_level_refusals_name_their_site(self):
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        source = levels + self.desktop
        calls = re.findall(r"(?m)^ *Call InvalidLevels$", source)
        reasons = re.findall(r'(?m)^ *StrCpy \$0 "([^"\n]+)"\n *Call InvalidLevels$', source)
        self.assertTrue(calls)
        self.assertEqual(len(reasons), len(calls))
        self.assertEqual(len(set(reasons)), len(reasons))
        self.assertIn('$0. $WdmReason $NdisReason (system=$LevelSystem, machine=$Wdm600Machine)',
                      levels.split("Function InvalidLevels\n")[1].split("FunctionEnd")[0])
        for branch in re.findall(r"(?m)^ *(?:StrCmp|IfErrors) [^\n]+\n"
                                 r' *StrCpy \$0 "[^"\n]+"\n *Call InvalidLevels$', source):
            self.assertTrue(branch.splitlines()[0].endswith("+3"), branch)

    def test_native_silent_wdm_request_and_default(self):
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        parser = levels.split("Function ReadLevelSwitches\n")[1].split("FunctionEnd")[0]
        self.assertIn('StrCpy $3 $1 5\n    ${If} $3 == "/WDM="\n'
                      '      StrCmp $WdmRequested "" 0 invalid\n'
                      '      StrCpy $WdmRequested $1 "" 5', parser)
        self.assertIn('${ElseIf} $1 == "/WDM120"\n      StrCpy $Approximate 1', parser)
        self.assertIn('${If} $3 == "/WDM"\n', parser)
        init = self.desktop.split("Function .onInit\n")[1].split("FunctionEnd")[0]
        self.assertIn('  ${If} $Approximate == 1\n'
                      '  ${AndIf} $NativeWdm != ""\n'
                      '    ${If} $WdmNtAddon != 1\n'
                      '    ${OrIf} $WdmRequested != "6.00"\n', init)
        self.assertIn('StrCpy $Target $DefaultWdm', init)
        apply_request = levels.split("Function ApplyWdmRequest\n")[1].split("FunctionEnd")[0]
        self.assertIn('${If} $WdmRequested != ""\n    StrCpy $Target $WdmRequested', apply_request)
        resolve = levels.split("Function ResolveLevels\n")[1].split("FunctionEnd")[0]
        self.assertIn('!insertmacro WdmLevels CheckLevel\n'
                      '  ${If} $WdmNtAddon == 1\n'
                      '    StrCpy $Approximate ""\n'
                      '    ${If} $WdmValue == 0x600\n'
                      '      StrCpy $Approximate 2', resolve)
        components = self.desktop.split("Function ApplyLevelComponents\n")[1].split("FunctionEnd")[0]
        self.assertIn('!insertmacro UnselectSection ${SecWdm120}\n'
                      '  ${If} $WdmNtAddon == 1\n'
                      '    ${If} $Approximate != ""\n'
                      '      !insertmacro SelectSection ${SecWdm120}', components)
        base = self.desktop.split('Section "-WINWDM base"\n')[1].split("SectionEnd")[0]
        # Every system, the 98 family too, places the base kit with no
        # component (design record 0111, section 14).
        self.assertIn('Call PlanNativeAddon\n'
                      '    Call CheckInstallDestination\n', base)
        self.assertNotIn('${AndIf} $Wdm9x == 1\n      Return', base)

    def test_adopted_wdm_staging_and_selection(self):
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        native = (INSTALLER / "setup_wks600.nsh").read_text(encoding="ascii")

        def function(body, name):
            return body.split(f"Function {name}\n", 1)[1].split("FunctionEnd", 1)[0]

        def ordered(body, *steps):
            cursor = 0
            for step in steps:
                cursor = body.index(step, cursor) + len(step)

        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
        ordered(function(kmdf, "KmdfConfigure"),
                'StrCpy $KmdfRequested "own"', '${ElseIf} $KmdfRequested == "none"',
                'configured:', 'Call KmdfUpdateLevel600')
        ordered(function(kmdf, "KmdfUpdateLevel600"),
                '${SectionIsSelected} ${SecKmdf}', '$KmdfRequested == "own"',
                '$KmdfOwnArch != ""', '$LevelSystem == "WINXP"', '$LevelSystem == "WIN2003"',
                '$LevelSystem == "WINVISTA"', 'StrCpy $KmdfPreviousWdmTarget $Target',
                'StrCpy $KmdfNeedsLevel600 1', 'Return', '$WdmRequested == ""',
                '$WdmLevelPageChoice != 1', 'StrCpy $Target $KmdfPreviousWdmTarget',
                'StrCpy $KmdfNeedsLevel600 0')
        ordered(function(levels, "TargetPage"), 'Call KmdfUpdateLevel600',
                '$KmdfNeedsLevel600 == 1', 'StrCpy $Target "6.00"')
        ordered(self.desktop, 'Section "-WINWDM base"', 'Call KmdfUpdateLevel600',
                '$KmdfNeedsLevel600 == 1', 'Call ResolveLevels', 'Call ApplyLevelComponents',
                'Call CheckNativeWdmChoice')

        resolve = function(levels, "ResolveLevels")
        ordered(resolve, '$KmdfNeedsLevel600 == 1', '$WdmRequested == ""',
                '$WdmLevelPageChoice != 1', 'StrCpy $Target "6.00"', 'WdmLevels CheckLevel',
                '$WdmValue == 0x600', 'StrCpy $Approximate 2')
        self.assertNotIn('Return', resolve)
        self.assertIn('StrCpy $WdmLevelPageChoice 0', function(levels, 'DetectLevelSystem'))
        validate = function(levels, 'ValidateNativeWdmChoice')
        ordered(validate, '$LevelSystem == "WINVISTA"', '$Wdm600Machine == amd64',
                '$Target == "6.00"', 'WDM600_VISTA_AMD64')
        ordered(validate, '$KmdfNeedsLevel600 == 1', '$Target != "6.00"',
                'The selected KMDF route requires WDM 6.00.')
        init = function(self.desktop, '.onInit')
        ordered(init, 'Call ApplyWdmRequest', 'Call KmdfReadInstalled', '$WdmRequested == "6.00"',
                'Call CheckNativeWdmChoice',
                'Call KmdfConfigure', 'Call ResolveLevels', '${OrIf} ${Silent}', 'Call CheckNativeWdmChoice')
        ordered(function(levels, 'TargetLeave'), 'Call ValidateNativeWdmChoice', 'Abort',
                'Call ResolveLevels', 'Call PreflightWindows7')
        ordered(function(self.desktop, 'CheckNativeWdmChoice'), 'Call ValidateNativeWdmChoice',
                'Push "$0 (system=$LevelSystem, machine=$Wdm600Machine)"',
                'Call AppendSetupLog', 'MessageBox', 'SetErrorLevel 2', 'Abort')
        base = self.desktop.split('Section "-WINWDM base"', 1)[1].split("SectionEnd", 1)[0]
        ordered(base, 'Call CheckNativeWdmChoice', 'Call PreflightWindows7', 'File ')
        self.assertNotIn('Call InvalidLevels', function(self.desktop, "PreflightWindows7").split('StrCpy $R6 0')[0])
        option = self.desktop.split('SecWdm120\n', 1)[1].split('SectionEnd', 1)[0]
        ordered(option, '$Wdm600Machine != ""', '$WdmValue == 0x600',
                'Call CheckNativeWdmChoice', 'Call Wdm600Install')
        ordered(option, 'Call Wdm600Take', 'Call Wdm2000Repair', 'IfErrors w2k_change_failed',
                'Call PlaceSystemUsbd',
                'w2k_change_failed:', 'Call Wdm120DropMark', 'Call MaintenanceFailed')
        hostctl = (SRC / "qa/hostctl.c").read_text(encoding="ascii")
        stubs = hostctl.split("static int wdm120Stubs(int argc, char **argv)\n", 1)[1]
        stubs = stubs.split("\n}", 1)[0]
        ordered(stubs, 'if (argc != 4', 'HOSTCTL wdm120 adopt SERVICE', 'return 2;',
                'return adoptionApply(')
        self.assertNotIn('wdm120Set(', stubs)
        install = function(self.desktop, "Wdm600Install")
        ordered(install, 'Call Wdm600Take', 'IfErrors failed', 'Call Wdm600StageDirectory',
                '$Wdm600Machine == amd64', 'Call Wdm600PayloadAmd64', '${Else}',
                'Call Wdm600PayloadX86', 'IfErrors discard', 'Call Wdm600Commit',
                'IfErrors discard', 'Call Wdm120DropMark')
        commit = function(native, "Wdm600Commit")
        ordered(commit, 'Wdm600CheckPayload WKS600L.SYS', 'Wdm600CheckPayload WKS600U.SYS',
                '$Wdm600Changed == 1', 'Call Wdm600Unused', 'IfErrors w600_failed',
                'Wdm600StageFile WKS600L.SYS', 'Wdm600StageFile WKS600U.SYS',
                'Wdm600PublishFile WKS600L.SYS', 'Wdm600PublishFile WKS600U.SYS',
                'StrCpy $Wdm600Level 2', 'Call WdmNtPublish')
        publish = function(native, '${prefix}WdmNtPublish')
        ordered(publish, 'WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm600Level',
                'SetRegView 64', 'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Wdm600Level',
                'IfErrors rollback', 'rollback:', 'SetRegView 32')
        for prefix in ("", "un."):
            removal = (function(self.desktop, "RemoveDeselectedComponents") if not prefix
                       else self.desktop.split('Section "Uninstall"', 1)[1])
            ordered(removal, f"Call {prefix}Wdm600Take", f"Call {prefix}Wdm600Remove")
        uninstall = self.desktop.split('Section "Uninstall"', 1)[1]
        ordered(uninstall, 'Call un.Wdm2000CheckClaims', 'Delete "$SYSDIR\\drivers\\WKW120A.SYS"',
                'IfFileExists "$SYSDIR\\drivers\\WKW120.SYS" wdm120_delete_kept',
                'Wdm2000DropClaims wdm120_delete_kept', 'DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"')
        scans = function(native, '${prefix}Wdm600Unused')
        ordered(scans, "wdm120 inuse'", 'IfErrors failed', "wdm120 inuse-kmdf'", 'IfErrors failed')
        self.assertNotRegex(install + native, r'ExecWait[^\n]*wdm120 (adopt|release)\b')

    def test_adopted_wdm_recovery_order(self):
        native = (INSTALLER / "setup_wks600.nsh").read_text(encoding="ascii")

        def ordered(body, start, end, *steps):
            tail = body.split(start + "\n", 1)[1].split(end + "\n", 1)[0]
            for step in steps:
                _, found, tail = tail.partition(step)
                self.assertTrue(found, f"{start} is missing or misorders {step}")

        ordered(native, '!macro Wdm600ReadClaim prefix name', '!macroend',
                'Wdm600ReadJournal', 'Call ${prefix}Wdm600FileHash',
                '$Wdm600Hash != $Wdm600Pending', 'Call ${prefix}Wdm600FileHash',
                'StrCpy $Wdm600TempHash $Wdm600Hash', 'StrLen $0 $Wdm600Pending',
                'StrCmp $0 64 0 w600_failed')
        ordered(native, '!macro Wdm600RetireTemp name', '!macroend',
                'Delete "$Wdm600Drivers\\${name}.WKS"', 'IfErrors w600_failed',
                '$Wdm600Live == $Wdm600Pending', 'WriteRegStr', 'FlushSetupKey',
                'DeleteKitValue "${ARP}" "Wdm600${name}Pending"', 'FlushSetupKey', 'StrCpy $Wdm600Pending ""')
        ordered(native, '!macro Wdm600StageFile name', '!macroend',
                '$Wdm600Live == $Wdm600Wanted', '$Wdm600TempHash != $Wdm600Wanted',
                'Wdm600RetireTemp', '$Wdm600Live != $Wdm600Wanted', 'Wdm600PrepareMove')
        ordered(native, '!macro Wdm600PrepareMove name source', '!macroend',
                '"Wdm600${name}Pending" "$Wdm600Wanted"', 'FlushSetupKey', 'CopyFileA',
                'Call Wdm600FileHash', 'StrCmp $Wdm600Hash $Wdm600Wanted', 'FlushSetupPath')
        ordered(native, '!macro Wdm600PublishFile name', '!macroend',
                '$Wdm600Live != $Wdm600Hash', 'StrCmp $Wdm600TempHash $Wdm600Hash',
                'StrCmp $Wdm600Pending $Wdm600Hash', 'Wdm600Move')
        ordered(native, 'Function Wdm600Commit', 'FunctionEnd',
                '"Wdm600Templates" 1', 'FlushSetupKey "${ARP}" w600_failed',
                'Wdm600StageFile WKS600L.SYS', 'Wdm600PublishFile WKS600U.SYS',
                'Call Wdm600RestoreFiles', 'Call WdmNtPublish', 'IfErrors w600_failed',
                '"Wdm600Templates" 2', 'IfErrors undo_publish', 'FlushSetupKey "${ARP}" undo_publish',
                'Return', 'undo_publish:', 'Call Wdm600UndoPublish', '"Wdm600Templates" 1',
                'FlushSetupKey "${ARP}" w600_failed', 'w600_failed:')
        ordered(native, 'Function ${prefix}WdmNtPublish', 'FunctionEnd',
                'Wdm600ReadOption "${N51REPORTKEY}" 1 $Wdm120ApproxBefore failed',
                'StrCpy $0 0x101', 'Wdm600ReadOption "${ARP}" r0 $Wdm600SoftwareBefore failed',
                'DeleteKitValue "${N51REPORTKEY}" "WdmApproximate" rollback',
                'WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm600Level',
                'IfErrors rollback', 'SetRegView 64', 'StrCpy $0 0x103',
                'Wdm600DeleteNativeOption rollback', 'DeleteKitValue "${ARP}" "WdmApproximate" rollback',
                'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Wdm600Level', 'IfErrors rollback',
                'SetRegView 32', 'Wdm600FlushOption "${N51REPORTKEY}" 3 rollback',
                'Wdm600FlushOption "${ARP}" r0 rollback', 'Return',
                'rollback:', 'SetRegView 32', 'Call ${prefix}Wdm600UndoPublish', 'failed:', 'SetErrors')
        ordered(native, 'Function ${prefix}Wdm600UndoPublish', 'FunctionEnd',
                '$Wdm120ApproxBefore == ""', 'DeleteKitValue "${N51REPORTKEY}"',
                'WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore',
                'Wdm600FlushOption "${N51REPORTKEY}" 3 system_failed', 'system_failed:',
                'software:', 'ClearErrors', 'SetRegView 64', '$Wdm600SoftwareBefore',
                'Wdm600DeleteNativeOption', 'DeleteKitValue "${ARP}"', 'SetRegView 32',
                'Wdm600FlushOption "${ARP}" r0 software_failed')
        ordered(native, 'Function ${prefix}Wdm600Remove', 'FunctionEnd',
                'Call ${prefix}Wdm600Unused', 'IfErrors w600_failed', 'Call ${prefix}Wdm600NativeFiles',
                'Wdm600ReadClaim "${prefix}" WKS600L.SYS', 'Wdm600ReadClaim "${prefix}" WKS600U.SYS',
                '"Wdm600Templates" 1', 'FlushSetupKey "${ARP}" w600_failed', 'StrCpy $Wdm600Level 0',
                'Call ${prefix}WdmNtPublish', 'IfErrors w600_failed',
                '!if "${prefix}" == "un."', '${If} $Wdm600Machine == amd64', 'SetRegView 64',
                'DeleteRegKey /ifempty HKLM "${ARP}"', 'SetRegView 32', '${EndIf}', '!endif',
                'Wdm600RemoveFile "${prefix}" WKS600L.SYS', 'Wdm600RemoveFile "${prefix}" WKS600U.SYS',
                'Call ${prefix}Wdm600RestoreFiles', 'IfErrors w600_failed',
                'DeleteKitValue "${ARP}" "Wdm600Templates"', 'FlushSetupKey')
        ordered(native, 'Function Wdm2000Commit', 'FunctionEnd',
                'Wdm2000Claim WKW120A.SYS', 'Call Wdm600Unused',
                'Wdm2000BackUp WKW120A.SYS', '${EndIf}', 'StrCpy $Wdm2000BackedUp 1',
                'FlushSetupKey "${ARP}" w600_failed',
                'Wdm600StageFile WKW120.SYS', 'Wdm600StageFile WKW120A.SYS',
                'Wdm600PublishFile WKW120.SYS', 'Wdm600PublishFile WKW120A.SYS',
                'FlushSetupKey', 'Call WdmNtPublish', 'IfErrors w600_failed', 'w600_failed:',
                '$Wdm2000BackedUp == 1', 'Call Wdm2000Rollback', 'StrCpy $Wdm2000BackedUp 2')
        ordered(native, '!macro Wdm2000Restore name', '!macroend',
                'Wdm600ReadClaim', 'Wdm600RetireTemp', '$Wdm2000Changed == 1',
                'Call Wdm600FileHash', '$Wdm600Hash != $Wdm600Live', '$Wdm600Hash == ""',
                'Wdm600RemoveFile', 'Wdm600PrepareMove', 'Wdm600Move', 'DeleteKitValue')
        ordered(native, '!macro Wdm2000TryRestore name', '!macroend',
                'ClearErrors', 'Call Wdm2000Restore_${name}', 'IfErrors 0 +2', 'StrCpy $Wdm2000BackedUp 2')
        ordered(native, 'Function Wdm2000Rollback', 'FunctionEnd',
                'FlushSetupKey "${ARP}" w600_failed',
                'Wdm2000TryRestore WKW120A', 'Wdm2000TryRestore WKW120U',
                'Wdm2000TryRestore WKW120L', 'Wdm2000TryRestore WKW120',
                'FlushSetupKey', 'StrCmp $Wdm2000BackedUp 2 w600_failed')
        ordered(self.desktop, 'Function Wdm2000DiscardStage', 'FunctionEnd',
                'StrCmp $Wdm2000BackedUp 2 staged', 'WKW120.SYS.OLD', 'WKW120A.SYS.OLD',
                'staged:', 'WKW120.SYS"', 'WKW120A.SYS"', 'StrCmp $Wdm2000BackedUp 2 done',
                'RMDir', 'done:')
        ordered(native, '!macro Wdm2000CheckRemoval prefix name', '!macroend',
                'Wdm600ReadJournal', 'Wdm600ReadClaim', 'Wdm600RetireTemp')
        ordered(native, '!macro Wdm2000DropClaim name failure', '!macroend',
                '"Wdm600${name}Pending"', '"Wdm600${name}"')
        ordered(self.desktop, 'Section "Uninstall"', 'SectionEnd',
                '"Wdm600Templates" w600_uninstall_failed',
                'Call un.Wdm600Take', 'IfErrors w600_uninstall_failed',
                'Call un.Wdm600Unused', 'IfErrors w600_uninstall_failed',
                'Call un.KmdfRemove', '${If} $KmdfResult != ""',
                '${If} $KmdfResult != "${KMDF_RESTART}"',
                'Abort "The KMDF framework could not be removed. The kit was retained."',
                'SetErrorLevel 2', 'Abort "$KmdfResult"',
                '${If} $Wdm120Held == 1', '${If} $InstalledWdm600 != ""',
                'Call un.Wdm600Remove', 'IfErrors w600_uninstall_failed', '${Else}',
                'StrCpy $Wdm600Level 0', 'Call un.WdmNtPublish', 'IfErrors w600_uninstall_failed')

    def test_native_machine_probe_and_refusals(self):
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        native = (INSTALLER / "setup_wks600.nsh").read_text(encoding="ascii")
        probe = native.split("Function ${prefix}Wdm600NativeMachine\n")[1].split("FunctionEnd")[0]
        self.assertRegex(probe, r"(?s)StrCmp \$1 0 fallback.*"
                                r"GetNativeSystemInfo\(p r1\) v.*System::Free \$1.*"
                                r"IntOp \$0 \$0 & 0xffff.*"
                                r'\$0 == 0\s+StrCpy \$Wdm600Machine x86.*'
                                r'\$0 == 9\s+StrCpy \$Wdm600Machine amd64.*'
                                r'StrCmp \$0 65535 0 done\s+fallback:\s+;[^\n]+\n'
                                r'    ReadEnvStr \$0 "PROCESSOR_ARCHITEW6432"\n'
                                r'    StrCmp \$0 "" 0 env_machine\n'
                                r'    ReadEnvStr \$0 "PROCESSOR_ARCHITECTURE"\n'
                                r'  env_machine:.*'
                                r'\$0 == "AMD64"\s+StrCpy \$Wdm600Machine amd64.*'
                                r'\$0 == "x86"\s+StrCpy \$Wdm600Machine x86')
        detect = levels.split("Function DetectLevelSystem\n")[1].split("FunctionEnd")[0]
        self.assertIn('StrCmp $LevelSystem "" unknown_system', detect)
        self.assertIn(r'IfFileExists "$SYSDIR\VMM32.VXD" 0 missing_ntkern', detect)
        self.assertIn('Call Wdm600NativeMachine\n    StrCmp $Wdm600Machine "" unknown_machine', detect)
        self.assertRegex(detect, r'(?s)Return\s+unknown_system:\s+StrCpy \$0 "Unsupported[^"]+"'
                                 r'\s+Goto bad_system\s+missing_ntkern:\s+StrCpy \$0 "Windows 98[^"]+"'
                                 r'\s+Goto bad_system\s+unknown_machine:\s+StrCpy \$0 "Unsupported[^"]+"'
                                 r'\s+bad_system:\s+Push "\$0 \(system=\$LevelSystem, machine=\$Wdm600Machine\)"'
                                 r'\s+Call AppendSetupLog\s+MessageBox')

    def test_windows_2000_native_wdm_wiring(self):
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        native = (INSTALLER / "setup_wks600.nsh").read_text(encoding="ascii")
        self.assertIn('${If} $LevelSystem == "WIN2000"\n    StrCpy $WdmNtAddon 1', levels)
        self.assertIn('${If} $LevelSystem == "WIN2000"\n    StrCpy $Wdm600Machine x86\n    Return', native)
        self.assertIn('StrCmp $Wdm600Machine amd64 0 failed', native)
        self.assertIn('i .r0\'\n    ${If} $0 == 1\n      StrCpy $Wdm600Redirected ""', native)
        init = self.desktop.split("Function un.onInit\n")[1].split("FunctionEnd")[0]
        self.assertIn('${If} $LevelSystem == "WIN2000"', init)
        self.assertIn('Call un.Wdm600NativeMachine', init)
        self.assertIn('${AndIfNot} ${IsWin2000}\n      Call un.Ndis51CheckState', self.desktop)
        base = self.desktop.split('Section "-WINWDM base"')[1].split('SectionEnd')[0]
        self.assertIn('${If} $WdmNtAddon == 1\n      Call RefreshWdmSetupTools', base)
        self.assertIn('${If} $NativeWdm != ""\n    ${If} $WdmNtAddon == 1\n'
                      '      SetOutPath "$INSTDIR\\HOST"\n      IfErrors failed\n'
                      '      File "../build/HOSTCTL.EXE"', base)
        maintenance = self.desktop.split('Function ReadMaintenance\n')[1].split('FunctionEnd')[0]
        self.assertIn('${If} $WdmNtAddon == 1\n      !insertmacro Ndis620ReadValue DWORD $InstalledWdm600',
                      maintenance)
        self.assertIn('${ElseIf} $InstalledWdm120 == 2\n          StrCpy $CurrentWdm "1.20"', maintenance)

    def test_windows_7_gates_and_generated_rows(self):
        gate = self.data["gates"]["WDM600"]
        self.assertEqual(gate[0], "offered")
        before = render(self.data)
        for system in ("WIN2000", "WINXP", "WIN2003", "WINVISTA"):
            row = self.data["systems"][system]
            self.assertEqual((policy(self.data, row)[5][-1], policy(self.data, row)[9]), ("A", ""))
            self.assertNotEqual(row[2], "6.00")
        gate[0] = "greyed"
        for system in ("WIN2000", "WINXP", "WIN2003", "WINVISTA"):
            row = self.data["systems"][system]
            self.assertEqual((policy(self.data, row)[5][-1], policy(self.data, row)[9]), ("G", gate[1]))
        for path, lines in render(self.data).items():
            self.assertNotEqual(lines, before[path])
        for lines in render(self.data).values():
            for level, value in (("6.00", "0x600"), ("6.20", "0x614")):
                row, = [line for line in lines if f'"{level}"' in line and value in line]
                self.assertIn(value, row)

    def test_win95_receipt_follows_a_level_put_back(self):
        """A W= or N= receipt line goes on the disk before its SYSTEM.INI
        entry; every failure that puts the kit's record back appends the
        record's own text after it, so a kept receipt never owns an entry
        the run did not leave."""
        def block(start, end):
            return self.desktop.split(start, 1)[1].split(end, 1)[0]

        def ordered(text, *steps):
            at = 0
            for step in steps:
                at = text.find(step, at)
                if at < 0:
                    return False
                at += len(step)
            return True

        receipt = r'${If} ${FileExists} "$INSTDIR\${DESKTOP_RECEIPT}"'
        restore = block("Function RestoreWdm95Choice\n", "FunctionEnd")
        self.assertTrue(ordered(
            restore, "${If} $Wdm95MaxChanged == 1",
            "!insertmacro RestoreWdm95Setting WdmMaxLevel $Wdm95MaxBefore WdmMaxLevelValue $Wdm95MaxRecord Str",
            receipt, 'StrCpy $R0 "W=$Wdm95MaxRecord"', "Call AppendDesktopReceipt", "${If} ${Errors}",
            "StrCpy $1 1", "${If} $1 == 1"))
        save = block("Function SaveMaintenanceLevels\n", "FunctionEnd")
        self.assertTrue(ordered(
            save, 'StrCpy $R0 "N=$R0"', "Call AppendDesktopReceipt", "IfErrors ndis95_back",
            "ndis95_back:", 'DeleteRegValue HKLM "${ARP}" "NdisMaxLevelWritten"',
            'WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$1"', receipt, 'StrCpy $R0 "N=$1"',
            "Call AppendDesktopReceipt", "Goto failed", "ndis95_written:"))
        cleanup = block("Function NdisCleanup\n", "FunctionEnd")
        self.assertTrue(ordered(
            cleanup, '!insertmacro DeleteKitValue "${ARP}" "NdisMaxLevelWritten" cleanup_record_failed',
            'StrCpy $NdisIniWritten ""', receipt, 'StrCpy $R0 "N="', "Call AppendDesktopReceipt",
            "Goto cleanup_undo", "cleanup_record_failed:"))
        # Each W= or N= append before an entry write has one of the put-backs
        # above on its failure path.
        self.assertTrue(ordered(self.desktop, 'StrCpy $R0 "W=$Target"', "Call AppendDesktopReceipt",
                                "IfErrors rollback", "StrCpy $Wdm95MaxChanged 1"))
        self.assertTrue(ordered(save, 'StrCpy $R0 "W=$Target"', "Call AppendDesktopReceipt",
                                "IfErrors failed", "StrCpy $Wdm95MaxChanged 1"))
        section = block('Section /o "NDIS layer (optional)" SecNdis', "SectionEnd")
        self.assertTrue(ordered(section, 'StrCpy $NdisIniWritten "record"', 'StrCpy $R0 "N=$NdisLevel"',
                                "Call AppendDesktopReceipt", "IfErrors ndis_failed"))

    def test_nt3_maintenance_clears_wdm_cap(self):
        service = (SRC / "gui/service.c").read_text(encoding="ascii")
        writer = service.split("BOOL WkChangeLevels(", 1)[1].split("\n}", 1)[0]
        self.assertRegex(writer, r"(?s)optIn\s*==\s*2.*RegDeleteValueA\(key,\s*levelNames\[0\]\)")

    def test_nt3_saved_ndis620_requires_the_layer(self):
        gui = (SRC / "gui/gui.c").read_text(encoding="ascii")
        main = gui.split("int PASCAL WinMain(", 1)[1]
        self.assertIn("currentNdis==0x614 && (!installedNdis || !WkNdis620Installed())", main)

    def test_nt3_explicit_wdm600_repairs_ceiling(self):
        """An explicit 6.00 over a 6.00 whose WdmMaxLevel remains clears it."""
        gui = (SRC / "gui/gui.c").read_text(encoding="ascii")
        choices = gui.split("static BOOL installChoices(", 1)[1].split("\n}", 1)[0]
        self.assertIn("WkSetupWdmRepair(maintenance,explicitWdm,wdm,currentApproximate,currentCeiling)",
                      choices)
        self.assertIn("optIn==currentApproximate && !repair ? -1", choices)
        self.assertIn("wdm==currentWdm && !repair ? 0 : wdm", choices)
        main = gui.split("int PASCAL WinMain(", 1)[1]
        self.assertEqual(gui.count("currentCeiling=currentWdm;"), 1)
        self.assertLess(main.index("currentCeiling=currentWdm;"),
                        main.index("if (currentApproximate==2) currentWdm=0x600;"))
        self.assertIn("explicitWdm=levels.wdm!=0;", gui)
        handler = gui.split("case BOX_WDM:", 1)[1].split("return 0;", 1)[0]
        self.assertIn("explicitWdm=TRUE;", handler)

    def test_nt3_draft_wording(self):
        gui = (SRC / "gui/gui.c").read_text(encoding="ascii")
        self.assertNotIn("KMDF choice: lane", gui)
        for phrase in ("Allow approximate WDM 1.20", "WDM 6.00 is approximate"):
            self.assertIn(phrase, gui)
            prefix = gui.split(phrase, 1)[0]
            self.assertIn("Draft wording", "\n".join(prefix.splitlines()[-4:]))

    def test_settings_and_native_skip(self):
        base = self.desktop.split('Section "-WINWDM base"')[1].split("SectionEnd")[0]
        self.assertIn('  ${If} $Maintenance != 1\n    Call PlanNativeAddon\n'
                      '    Call CheckInstallDestination\n'
                      '  ${EndIf}\n  Call PreflightWindows7', base)
        self.assertIn('WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue', base)
        self.assertIn('WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $NdisValue', self.desktop)
        self.assertIn(r'WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel" "$Target"', base)
        self.assertIn(r'WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"', self.desktop)
        self.assertNotIn('W130.', self.desktop)

    def test_maintenance_600_brings_files(self):
        """WDM 6.00 in maintenance never stands on files of an earlier kit."""
        marker = 'ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"'
        write2 = 'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate'
        section = self.desktop.split('Section /o "Report WDM 1.20 (approximate)" SecWdm120')[1]
        section = section.split("SectionEnd")[0]
        maintenance, fresh = section.split("StrCpy $Wdm120Placed \"\"", 1)
        # 98/Me: the file check is not behind the current value, and the
        # installed supplement is replaced before value 2 is written.
        head = maintenance.split("${If} $Approximate == 2")[0]
        self.assertNotIn("$CurrentApproximate", head)
        self.assertIn(marker, maintenance)
        refresh = maintenance.index("Call Refresh98Supplement")
        self.assertLess(maintenance.index("${If} $Approximate == 2"), maintenance.index(marker))
        self.assertLess(maintenance.index(marker), refresh)
        self.assertLess(refresh, maintenance.index(write2))
        branch = maintenance[refresh:maintenance.index(write2)]
        self.assertIn("${If} ${Errors}", branch)
        self.assertIn("Abort", branch)
        self.assertIn("SetErrorLevel 3", branch)
        self.assertNotIn("Write", branch)
        function = self.desktop.split("Function Refresh98Supplement")[1].split("FunctionEnd")[0]
        body, labels = function.split("  refresh_swap_back:", 1)
        for name in ("../build/WKW120.VXD", "../build/W120/WKW120.SYS",
                     "../build/W120/WKW1209.SYS", "../build/detect/WKD*.SYS"):
            self.assertIn(f'File "{name}"', body)
        # A WKW120.OLD of an interrupted run is refused, never deleted.
        self.assertNotIn(r'RMDir /r "$SYSDIR\WKW120.OLD"', body.split("Rename")[0])
        self.assertLess(body.index(r'IfFileExists "$SYSDIR\WKW120.OLD\*.*" refresh_refused'),
                        body.index('File "../build/WKW120.VXD"'))
        # Written whole and checked beside the folder, then two renames.
        out = body.index(r'Rename "$SYSDIR\WKW120" "$SYSDIR\WKW120.OLD"')
        into = body.index(r'Rename "$SYSDIR\WKW120.NEW" "$SYSDIR\WKW120"')
        self.assertLess(body.index(r'IfFileExists "$SYSDIR\WKW120.NEW\WKD*.SYS" 0 refresh_clean'), out)
        self.assertLess(out, into)
        self.assertLess(into, body.index('WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1'))
        self.assertNotIn("CopyFiles", function)
        self.assertNotIn("WdmApproximate", function)
        self.assertNotIn("Wdm600Files", labels)
        self.assertIn(r'Rename "$SYSDIR\WKW120.OLD" "$SYSDIR\WKW120"', labels.split("refresh_restore:")[1])
        self.assertIn("StrCpy $Wdm120Damaged 1", labels.split("refresh_damaged:")[1])
        self.assertIn("SetErrors", labels.split("refresh_refused:")[1])
        # Any 98/Me maintenance first puts back a set an interrupted swap left
        # in WKW120.OLD with no WKW120, before any step that can abort (the
        # base section's first step), and again in the supplement's section.
        head = maintenance.split("${If} $Approximate == 2")[0]
        self.assertIn("Call Recover98Supplement", head)
        base = self.desktop.split('Section "-WINWDM base"')[1].split("SectionEnd")[0]
        first = base.index("Call Recover98Supplement")
        self.assertLess(first, base.index("Abort"))
        self.assertLess(first, base.index("Call CheckWdm95Choice"))
        recover = self.desktop.split("Function Recover98Supplement")[1].split("FunctionEnd")[0]
        live = recover.index(r'IfFileExists "$SYSDIR\WKW120\*.*" recover_live')
        kept = recover.index(r'IfFileExists "$SYSDIR\WKW120.OLD\WKW120.VXD" 0 recover_done')
        back = recover.index(r'Rename "$SYSDIR\WKW120.OLD" "$SYSDIR\WKW120"')
        self.assertLess(live, back)
        self.assertLess(kept, back)
        self.assertNotIn("Delete", recover)
        # A swap cut off after its second rename: WKW120.OLD is removed only
        # beside a whole live set; otherwise refused, naming the remedy.
        after = recover.split("  recover_live:")[1]
        removal = after.index(r'RMDir /r "$SYSDIR\WKW120.OLD"')
        self.assertLess(after.index(r'IfFileExists "$SYSDIR\WKW120\WKW120.VXD" 0 recover_refused'), removal)
        self.assertLess(after.index(r'IfFileExists "$SYSDIR\WKW120\WKW120.SYS" 0 recover_refused'), removal)
        self.assertEqual(recover.count("RMDir"), 1)
        refused = after.split("  recover_refused:")[1]
        self.assertIn(
            r'"Setup could not finish recovering the WDM supplement. Files may remain in '
            r'$SYSDIR\WKW120 and $SYSDIR\WKW120.OLD. Remove the kit and install this one."',
            refused)
        self.assertIn("Abort", refused)
        self.assertIn("Abort", recover.split("IfErrors 0 recover_put_back")[1].split("recover_put_back:")[0])
        # A fresh placement records that its files read value 2.
        self.assertLess(fresh.index(r'WriteRegStr HKLM "${W120VXD}" "StaticVxD"'),
                        fresh.index('WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1'))
        # 95: an earlier WINWDM.386 is not replaced in maintenance, so 6.00 is
        # refused there before any component changes, whatever the current value.
        base = self.desktop.split('Section "-WINWDM base"')[1].split("SectionEnd")[0]
        refusal = base.index(marker)
        guard = base[:refusal].rsplit("${If} $Approximate == 2", 1)
        self.assertEqual(len(guard), 2)
        self.assertNotIn("$CurrentApproximate", guard[1])
        abort = base.index("Abort", refusal)
        self.assertNotIn("Write", base[refusal:abort])
        self.assertLess(abort, base.index("Call RemoveDeselectedComponents"))
        static_write = base.index(r'WriteRegStr HKLM "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"')
        self.assertLess(static_write, base.index('WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1', static_write))
        # 95 fresh install: once StaticVxD is written every failure takes the
        # rollback, which removes StaticVxD and the Wdm600Files this run wrote.
        static = r'WriteRegStr HKLM "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"' + "\n    IfErrors failed"
        after = base[base.index(static) + len(static):base.index("  rollback:")]
        self.assertNotIn("failed", after)
        self.assertLess(after.index("StrCpy $Wdm95FilesWritten 1"),
                        after.index('WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1'))
        rollback = base.split("  rollback:")[1].split("  failed:")[0]
        self.assertIn('${If} $Wdm95FilesWritten == 1\n        DeleteRegValue HKLM "${ARP}" "Wdm600Files"',
                      rollback)
        self.assertLess(rollback.index('DeleteRegValue HKLM "${ARP}" "Wdm600Files"'),
                        rollback.index('DeleteRegKey /ifempty HKLM "${ARP}"'))
        # Only an absent key or value lets rollback reach the file deletes.
        unreg = rollback.rsplit('${OrIf} $LevelSystem == "WIN95R2"', 1)[1]
        commands = [line.strip() for line in unreg.splitlines()
                    if line.strip() and not line.lstrip().startswith(";")]
        self.assertEqual(commands, [
            "ClearErrors",
            'DeleteRegValue HKLM "${VXD}" "StaticVxD"',
            "IfErrors 0 +2",
            "ClearErrors",
            'System::Call \'advapi32::RegOpenKeyExA(i 0x80000002, t "${VXD}", i 0, i 0x20019, *i .r3) i .r2\'',
            "StrCmp $2 2 win95_unregistered",
            "StrCmp $2 0 0 win95_unreg_uncertain",
            'System::Call \'advapi32::RegQueryValueExA(i r3, t "StaticVxD", i 0, i 0, i 0, *i .r4) i .r2\'',
            "System::Call 'advapi32::RegCloseKey(i r3)'",
            "StrCmp $2 2 win95_unregistered",
            "win95_unreg_uncertain:",
            "SetErrorLevel 2",
            'Abort "Setup could not remove the WINWDM.386 boot registration. Driver files were retained."',
            "win95_unregistered:",
            'DeleteRegKey /ifempty HKLM "${VXD}"',
            "${EndIf}",
        ])
        self.assertLess(base.index("win95_unreg_uncertain:"), base.index("  failed:"))
        # Removal takes the record and any side folders away.
        for name in ("RemoveKitRecords", "DefineRemove98Supplement"):
            body = self.desktop.split(f"!macro {name}")[1].split("!macroend")[0]
            self.assertIn('DeleteRegValue HKLM "${ARP}" "Wdm600Files"', body)
        removal = self.desktop.split("!macro DefineRemove98Supplement")[1].split("!macroend")[0]
        for side in ("NEW", "OLD"):
            self.assertIn(rf'RMDir /r "$SYSDIR\WKW120.{side}"', removal)

if __name__ == "__main__":
    if sys.argv[1:] == ["--storage-source"]:
        storage_source()
    elif sys.argv[1:] == ["--maintenance-source"]:
        storage_source(maintenance=True)
    else:
        main(argv=sys.argv[:1])
