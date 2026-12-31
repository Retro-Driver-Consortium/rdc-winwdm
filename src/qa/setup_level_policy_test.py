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
from check_nsis import approved_release_notes_source, supplement2000_source
from gen_levels import label, policy, render


def storage_source(maintenance=False):
    """Compile the production writers against the C test's registry doubles."""
    pieces = (
        ("gui/service.c", r"^static const char pendingLevels\[\].*"),
        ("gui/service.c", r"^static const char wdmLevelName\[\].*"),
        ("gui/service.c", r"^BOOL WkApproximateChoice\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkKeepSetupRecord\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkSaveLevels\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkClearPendingLevels\(.*?^\}"),
        ("qa/hostctl.c", r"^#define HOST_KEY .*"),
        ("qa/hostctl_lib.h", r"^static int HcHostDriversApply\(.*?^\}"),
        ("qa/hostctl.c", r"^static int setLevel\(.*?^\}"),
        ("qa/hostctl.c", r"^static int applySetupLevels\(.*?^\}"),
        ("gui/service.c", r"^static const char hostLevels\[\].*"),
        ("gui/service.c", r"^static HcAudioValue audioBefore.*"),
        ("gui/service.c", r"^static const char \*audioSaved.*"),
        ("gui/service.c", r"^static LONG openAudio\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkReadAudio\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkSaveAudio\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkRestoreAudio\(.*?^\}"),
        ("gui/service.c", r"^BOOL WkClearPendingAudio\(.*?^\}"),
        ("qa/hostctl.c", r"^static int setupAudioRead\(.*?^\}"),
        ("qa/hostctl.c", r"^static int applySetupAudio\(.*?^\}"),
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
                                     (installer / "setup_level_data.nsh", b"0x600")):
                original = candidate.read_bytes()
                candidate.write_bytes(original.replace(value, b"0x999", 1))
                check = subprocess.run(command, capture_output=True, text=True)
                self.assertEqual(check.returncode, 1)
                self.assertIn(candidate.name, check.stderr)
                candidate.write_bytes(original)

    def test_all_systems(self):
        expected = {
            "WIN95": ("", "1.00", "OAAAA"), "WIN95R2": ("", "1.00", "OAAAA"),
            "WIN98": ("1.00", "1.00", "OGGAA"), "WIN98SE": ("1.00", "1.00", "OGGAA"),
            "WINME": ("1.05", "1.05", "GOGAA"), "NT3": ("", "1.10", "OOOAA"),
            "NT4": ("", "1.10", "OOOAA"), "NT4SP3": ("", "1.10", "OOOAA"),
            "WIN2000": ("1.10", "1.10", "GGOAA"), "WINXP": ("1.20", "1.20", "GGGOA"),
            "WIN2003": ("1.30", "1.20", "GGGOA"), "WINVISTA": ("6.00", "1.20", "GGGOA"),
        }
        actual = {name: policy(self.data, row)[1:4]
                  for name, row in self.data["systems"].items()}
        self.assertEqual(actual, expected)
        for _, default, states in actual.values():
            self.assertEqual(states[list(self.data["wdm"]).index(default)], "O")

    def test_labels_and_gates(self):
        self.assertEqual(list(self.data["wdm"].values()),
                         ["Windows 98", "Windows Me", "Windows 2000", "Windows XP", "Windows 7"])
        self.assertEqual(label(self.data, "1.20"), "WDM 1.20 (Windows XP)")
        row = self.data["systems"]["WIN98SE"]
        gate = self.data["gates"]["WDM98"]
        self.assertEqual(policy(self.data, row)[3:5], ("OGGAA", ""))
        gate[0] = "greyed"
        self.assertEqual(policy(self.data, row)[3:5], ("OGGGA", gate[1]))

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
            r"(?m)^  \${EndIf}\n"
            r'  \${If} \$NativeWdm != ""\n'
            r'    StrCpy \$2 "\$2 On Windows 98 and Me both choices keep the system\'s WDM level\."\n'
            r'  \${EndIf}\n  \${NSD_CreateLabel} [^\n]+\.\$2"$')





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




    def test_own_kmdf_restart_report_prefixes(self):
        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
        helper = (SRC / "qa" / "wkwdfx" / "wkclaim_win.c").read_text(encoding="ascii")
        running = re.search(r'!define KMDF_RUNNING_BOOT "([^"]+)"', kmdf)[1]
        pending = re.search(r'!define KMDF_RESTART_PENDING "([^"]+)"', kmdf)[1]
        self.assertIn(f'printf("{running}%s.', helper)
        self.assertIn(f'printf("{pending}the pending KMDF renames,', helper)
        self.assertIn(f'printf("{pending}removing %s,', helper)
        report = kmdf.split("!macro KmdfRestartReport restart failed\n")[1].split("!macroend")[0]
        self.assertEqual(
            '  StrLen $1 "${KMDF_RUNNING_BOOT}"\n'
            '  StrCpy $1 $KmdfPlaceOutput $1\n'
            '  StrCmp $1 "${KMDF_RUNNING_BOOT}" ${restart}\n'
            '  StrLen $1 "${KMDF_RESTART_PENDING}"\n'
            '  StrCpy $1 $KmdfPlaceOutput $1\n'
            '  StrCmp $1 "${KMDF_RESTART_PENDING}" ${restart} ${failed}\n',
            report)

    def test_own_kmdf_remove_locked_result_on_both_sides(self):
        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
        codes = (SRC / "qa" / "wkwdfx" / "wkwdfx_core.h").read_text(encoding="ascii")
        locked_code = re.search(r"\bWKWDFX_LOCKED = (\d+),", codes)[1]
        self.assertIn(f"!define KMDF_LOCKED_CODE {locked_code}\n", kmdf)
        for name in ("GUARD", "DEFERRED"):
            code = re.search(rf"\bWKWDFX_{name} = (\d+),", codes)[1]
            self.assertIn(f"!define KMDF_{name}_CODE {code}\n", kmdf)
        removal = kmdf.split("Function ${prefix}KmdfRemove\n")[1].split("FunctionEnd")[0]
        commands = "\n".join(line for line in removal.splitlines() if not line.lstrip().startswith(";"))
        self.assertIn(
            '    Call ${prefix}KmdfReadLog\n'
            '    StrCpy $R9 $KmdfPlaceOutput\n'
            '    ${If} $0 == ${KMDF_GUARD_CODE}\n'
            '      StrCpy $KmdfResult "${KMDF_GUARD}"\n'
            '      Goto done\n'
            '    ${EndIf}\n'
            '    ${If} $0 == ${KMDF_LOCKED_CODE}\n'
            '      !insertmacro KmdfRestartReport restart fail\n'
            '      restart:\n'
            '      StrCpy $KmdfResult "${KMDF_RESTART}"\n'
            '      Goto done\n'
            '    ${EndIf}\n',
            commands)
        self.assertIn('  fail:\n    StrCpy $KmdfResult "1"\n', removal)
        self.assertNotIn('!if "${prefix}"', removal)
        self.assertIn('!insertmacro KmdfRemoveFunction ""\n!insertmacro KmdfRemoveFunction "un."\n', kmdf)
        self.assertIn(
            '      Goto done\n'
            '    ${EndIf}\n'
            '    StrCmp $0 ${KMDF_RECOVER_CODE} recover\n'
            '    ${If} $0 == ${KMDF_OWNERSHIP_REFUSED}\n',
            removal)
        self.assertIn(
            '      StrCmp $0 ${KMDF_OWNERSHIP_REFUSED} 0 fail\n'
            '      StrCpy $0 0\n'
            '    ${EndIf}\n'
            '    StrCmp $0 0 0 fail\n'
            '    ClearErrors\n'
            '    DeleteRegValue HKLM "${ARP}" "KmdfOwnSetup"\n',
            removal)
        self.assertIn('  StrCmp $R8 1 0 +2\n    Call ${prefix}KmdfUnstage\n', removal)

    def test_own_kmdf_install_guard_takes_its_record_back(self):
        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
        install = kmdf.split("Function KmdfInstallOwn\n")[1].split("FunctionEnd")[0]
        guard = install.split('  ${If} $0 == ${KMDF_GUARD_CODE}\n')[1].split('    Goto own_log\n')[0]
        commands = "\n".join(line for line in guard.splitlines() if not line.lstrip().startswith(";"))
        self.assertIn(
            '    ${If} $KmdfOwnRecord == "pending"\n'
            '      Call KmdfNextReport\n'
            '      !insertmacro KmdfHelper \'/SETUP status /SOURCE=own /DEST="$INSTDIR" "/LOG=$KmdfReport"\'\n'
            '      IfErrors own_log\n'
            '      Call KmdfReadLog\n'
            '      ${If} $0 == ${KMDF_ABSENT_CODE}\n'
            '        ClearErrors\n'
            '        DeleteRegValue HKLM "${ARP}" "KmdfOwnSetup"\n'
            '        IfErrors own_log\n'
            '        StrCpy $KmdfOwnRecord ""\n'
            '        StrCmp $KmdfInstalled "own" 0 +2\n'
            '          StrCpy $KmdfInstalled ""\n'
            '      ${EndIf}\n'
            '    ${EndIf}', commands)
        codes = (SRC / "qa" / "wkwdfx" / "wkwdfx_core.h").read_text(encoding="ascii")
        absent = re.search(r"\bWKWDFX_STATUS_ABSENT = (\d+),", codes)[1]
        self.assertIn(f"!define KMDF_ABSENT_CODE {absent}\n", kmdf)

    def test_own_kmdf_maintain_locked_result(self):
        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
        maintain = kmdf.split("Function KmdfMaintainOwn\n")[1].split("FunctionEnd")[0]
        self.assertIn(
            '!define KMDF_MAINTAIN_RESTART "Restart Windows and run Setup again. The framework '
            'was detached, so the component change is not complete until then."',
            kmdf)
        commands = "\n".join(line for line in maintain.splitlines() if not line.lstrip().startswith(";"))
        self.assertIn(
            '  Call KmdfReadLog\n'
            '  StrCmp $0 0 done\n'
            '  ${If} $0 == ${KMDF_DEFERRED_CODE}\n'
            '    StrCpy $KmdfResult "${KMDF_MAINTAIN_RESTART}"\n'
            '    Goto done\n'
            '  ${EndIf}\n'
            '  ${If} $0 == ${KMDF_GUARD_CODE}\n'
            '    StrCpy $KmdfResult "${KMDF_GUARD}"\n'
            '    Goto done\n'
            '  ${EndIf}\n'
            '  ${If} $0 == ${KMDF_LOCKED_CODE}\n'
            '    !insertmacro KmdfRestartReport restart failed\n'
            '    restart:\n'
            '    StrCpy $KmdfResult "${KMDF_MAINTAIN_RESTART}"\n'
            '    Goto done\n'
            '  ${EndIf}\n'
            '  failed:\n'
            '    StrCpy $KmdfResult "Setup could not retire the kit\'s old KMDF files. $KmdfPlaceOutput"\n'
            '  done:\n'
            '    Call KmdfUnstage',
            commands)

    def test_own_kmdf_maintenance_dispatches_restart_and_failure(self):
        components = self.desktop.split("Function RemoveDeselectedComponents\n")[1].split("FunctionEnd")[0]
        self.assertIn('    Call KmdfMaintainOwn\n    Call KmdfMaintenanceResult\n', components)
        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
        install = kmdf.split("Function KmdfInstall\n")[1].split("FunctionEnd")[0]
        self.assertIn(
            '  ${If} $KmdfRequested == ""\n'
            '    ${If} $KmdfOwnRecord != ""\n'
            '      Call KmdfMaintainOwn\n'
            '      StrCmp $KmdfResult "${KMDF_MAINTAIN_RESTART}" 0 +2\n'
            '        Call KmdfMaintenanceResult\n'
            '    ${EndIf}\n',
            install)
        self.assertIn(
            '  ${AndIfNot} ${SectionIsSelected} ${SecKmdf}\n'
            '    Call KmdfRemove\n'
            '    Call KmdfMaintenanceResult\n',
            components)
        result = self.desktop.split("Function KmdfMaintenanceResult\n")[1].split("FunctionEnd")[0]
        commands = "\n".join(line for line in result.splitlines() if not line.lstrip().startswith(";"))
        self.assertEqual(
            '  StrCmp $KmdfResult "" done\n'
            '  StrCmp $KmdfResult "${KMDF_RESTART}" restart\n'
            '  StrCmp $KmdfResult "${KMDF_MAINTAIN_RESTART}" restart\n'
            '  StrLen $0 "${KMDF_LEGACY_UNMARKED}"\n'
            '  StrCpy $0 $KmdfResult $0\n'
            '  StrCmp $0 "${KMDF_LEGACY_UNMARKED}" restart\n'
            '  Call MaintenanceFailed\n'
            '  restart:\n'
            '  MessageBox MB_OK|MB_ICONEXCLAMATION "$KmdfResult" /SD IDOK\n'
            '  SetErrorLevel 2\n'
            '  Call RedistBusy\n'
            '  Call RestartMark\n'
            '  ClearErrors\n'
            '  Push "Setup aborted: $KmdfResult"\n'
            '  Call AppendSetupLog\n'
            '  Abort "$KmdfResult"\n'
            '  done:',
            commands)

    def test_own_kmdf_uninstall_restart(self):
        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
        self.assertIn(
            '!define KMDF_UNINSTALL_RESTART "Setup detached the KMDF framework. '
            'Restart Windows and run Uninstall again. The kit will be kept until then."',
            kmdf)
        uninstall = self.desktop.split('Section "Uninstall"')[1].split("SectionEnd")[0]
        self.assertIn(
            '    Call un.KmdfRemove\n'
            '    ${If} $KmdfResult != ""\n'
            '      ${If} $KmdfResult != "${KMDF_RESTART}"\n'
            '        Abort "The KMDF framework could not be removed. The kit was retained."\n'
            '      ${EndIf}\n'
            '      MessageBox MB_OK|MB_ICONEXCLAMATION "${KMDF_UNINSTALL_RESTART}" /SD IDOK\n'
            '      SetErrorLevel 2\n'
            '      Abort "${KMDF_UNINSTALL_RESTART}"\n'
            '    ${EndIf}\n',
            uninstall)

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
        for value in ("KmdfOwnSetup", "KmdfVersion", "KmdfSetupPending", "KmdfHelperWritten"):
            installed, count = re.subn(
                rf'ReadRegStr (\$\w+) HKLM "\$\{{ARP\}}" "{value}"',
                rf'ReadINIStr \1 "$EXEDIR\\case.ini" "test" "{value}"', installed)
            self.assertEqual(count, 2 if value in ("KmdfOwnSetup", "KmdfVersion") else 1, value)
        # The 98-family record's mark is read through its own function, which
        # answers on Windows 95, 98 and Me only (setup_kmdf98.nsh).
        self.assertEqual(installed.count("Call Kmdf98ReadRecord\n"), 1)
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
Var KmdfResult
Var KmdfAvail
Section /o "KMDF" SecKmdf
SectionEnd
Function Kmdf98ReadRecord
  StrCpy $KmdfResult ""
  StrCpy $Kmdf98Record ""
FunctionEnd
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
                ("NT4", "", "", "1.9", "", "/SOUND95=on", None),
                ("NT4", "", "", "1.9", "", "/sound95=OFF", None),
                ("NT4", "", "", "1.9", "", "/SOUND95=1", None),
                ("NT4", "", "", "1.9", "", "/SOUND95=0", None),
                ("NT4", "", "", "1.9", "", "/SOUND95", "Unknown Setup switch"),
                ("NT4", "", "", "1.9", "", "/SOUND95=yes", "Unknown Setup switch"),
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
        self.assertIn('$0. $WdmReason (system=$LevelSystem, machine=$Wdm600Machine)',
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
        self.assertIn('${If} $3 == "/WDM="\n', parser)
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
        ordered(publish, 'WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm600Level',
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
                'Wdm600ReadOption "${WDMREPORTKEY}" 1 $Wdm120ApproxBefore failed',
                'StrCpy $0 0x101', 'Wdm600ReadOption "${ARP}" r0 $Wdm600SoftwareBefore failed',
                'DeleteKitValue "${WDMREPORTKEY}" "WdmApproximate" rollback',
                'WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm600Level',
                'IfErrors rollback', 'SetRegView 64', 'StrCpy $0 0x103',
                'Wdm600DeleteNativeOption rollback', 'DeleteKitValue "${ARP}" "WdmApproximate" rollback',
                'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Wdm600Level', 'IfErrors rollback',
                'SetRegView 32', 'Wdm600FlushOption "${WDMREPORTKEY}" 3 rollback',
                'Wdm600FlushOption "${ARP}" r0 rollback', 'Return',
                'rollback:', 'SetRegView 32', 'Call ${prefix}Wdm600UndoPublish', 'failed:', 'SetErrors')
        ordered(native, 'Function ${prefix}Wdm600UndoPublish', 'FunctionEnd',
                '$Wdm120ApproxBefore == ""', 'DeleteKitValue "${WDMREPORTKEY}"',
                'WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore',
                'Wdm600FlushOption "${WDMREPORTKEY}" 3 system_failed', 'system_failed:',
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
                'SetErrorLevel 2', 'Abort "${KMDF_UNINSTALL_RESTART}"',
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
        base = self.desktop.split('Section "-WINWDM base"')[1].split('SectionEnd')[0]
        self.assertIn('${If} $WdmNtAddon == 1\n      Call RefreshWdmSetupTools', base)
        # An upgrade refreshes the tools through RefreshWdmSetupTools (record 0177).
        self.assertIn('${If} $NativeWdm != ""\n    ${If} $WdmNtAddon == 1\n'
                      '      SetOutPath "$INSTDIR\\HOST"\n      IfErrors failed\n'
                      '      ${If} $UpgradeFrom != ""\n        Call RefreshWdmSetupTools\n'
                      '      ${Else}\n        File "../build/HOSTCTL.EXE"', base)
        maintenance = self.desktop.split('Function ReadMaintenance\n')[1].split('FunctionEnd')[0]
        self.assertIn('${If} $WdmNtAddon == 1\n      !insertmacro KitReadValue DWORD $InstalledWdm600',
                      maintenance)
        self.assertIn('${ElseIf} $InstalledWdm120 == 2\n          StrCpy $CurrentWdm "1.20"', maintenance)

    def test_windows_7_gates_and_generated_rows(self):
        gate = self.data["gates"]["WDM600"]
        self.assertEqual(gate[0], "offered")
        before = render(self.data)
        for system in ("WIN2000", "WINXP", "WIN2003", "WINVISTA"):
            row = self.data["systems"][system]
            self.assertEqual((policy(self.data, row)[3][-1], policy(self.data, row)[5]), ("A", ""))
            self.assertNotEqual(row[1], "6.00")
        gate[0] = "greyed"
        for system in ("WIN2000", "WINXP", "WIN2003", "WINVISTA"):
            row = self.data["systems"][system]
            self.assertEqual((policy(self.data, row)[3][-1], policy(self.data, row)[5]), ("G", gate[1]))
        for path, lines in render(self.data).items():
            self.assertNotEqual(lines, before[path])
        for lines in render(self.data).values():
            self.assertTrue(any('"6.00"' in line and "0x600" in line for line in lines))

    def test_win95_receipt_follows_a_level_put_back(self):
        """A W= receipt line goes on the disk before its SYSTEM.INI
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
        self.assertTrue(ordered(self.desktop, 'StrCpy $R0 "W=$Target"', "Call AppendDesktopReceipt",
                                "IfErrors rollback", "StrCpy $Wdm95MaxChanged 1"))
        self.assertTrue(ordered(save, 'StrCpy $R0 "W=$Target"', "Call AppendDesktopReceipt",
                                "IfErrors failed", "StrCpy $Wdm95MaxChanged 1"))
    def test_nt3_maintenance_clears_wdm_cap(self):
        service = (SRC / "gui/service.c").read_text(encoding="ascii")
        writer = service.split("BOOL WkChangeLevels(", 1)[1].split("\n}", 1)[0]
        self.assertRegex(writer, r"(?s)optIn\s*==\s*2.*RegDeleteValueA\(key,\s*wdmLevelName\)")


    def test_nt3_explicit_wdm600_repairs_ceiling(self):
        """An explicit 6.00 over a 6.00 whose WdmMaxLevel remains clears it."""
        gui = (SRC / "gui/gui.c").read_text(encoding="ascii")
        choices = gui.split("static BOOL installChoices(", 1)[1].split("\n}", 1)[0]
        self.assertIn("WkSetupWdmRepair(maintenance,explicitWdm,wdm,currentApproximate,currentCeiling)",
                      choices)
        self.assertIn("keepApproximate=keepSilentLevels || (maintenance && optIn==currentApproximate && !repair)", choices)
        self.assertIn("keepWdm=keepSilentLevels || (maintenance && wdm==currentWdm && !repair)", choices)
        self.assertIn("keepApproximate ? -1 : (int)optIn", choices)
        self.assertIn("keepWdm ? 0 : wdm", choices)
        main = gui.split("int PASCAL WinMain(", 1)[1]
        self.assertEqual(gui.count("currentCeiling=currentWdm;"), 1)
        self.assertLess(main.index("currentCeiling=currentWdm;"),
                        main.index("if (currentApproximate==2) currentWdm=0x600;"))
        self.assertIn("explicitWdm=levels.wdm!=0;", gui)
        handler = gui.split("case BOX_WDM:", 1)[1].split("return 0;", 1)[0]
        self.assertIn("explicitWdm=TRUE;", handler)

    def test_release_notes_wording_has_no_draft_marker(self):
        self.assertEqual(approved_release_notes_source(), [])

    def test_nt3_level_wording(self):
        gui = (SRC / "gui/gui.c").read_text(encoding="ascii")
        self.assertNotIn("KMDF choice: lane", gui)
        for phrase in ("Allow approximate WDM 1.20", "WDM 6.00 is approximate"):
            self.assertIn(phrase, gui)

    def test_settings_and_native_skip(self):
        base = self.desktop.split('Section "-WINWDM base"')[1].split("SectionEnd")[0]
        self.assertIn('  ${If} $Maintenance != 1\n    Call PlanNativeAddon\n'
                      '    Call CheckInstallDestination\n'
                      '  ${EndIf}\n  Call PreflightWindows7', base)
        self.assertIn('WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue', base)
        self.assertIn(r'WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel" "$Target"', base)
        self.assertNotIn('W130.', self.desktop)

    def test_maintenance_600_brings_files(self):
        """WDM 6.00 in maintenance never stands on files of an earlier kit."""
        marker = 'ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"'
        write2 = 'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate'
        section = self.desktop.split('Section /o "Report WDM 1.20 (approximate)" SecWdm120')[1]
        section = section.split("SectionEnd")[0]
        maintenance, fresh = section.split("StrCpy $Wdm120Placed \"\"", 1)
        # 98/Me: the file check is not behind the current value, and the
        # installed supplement is replaced before value 2 is written: for
        # the 6.00 choice without the marker, and whenever the installed
        # set is not this kit's (record 0179, section 3.4).
        head = maintenance.split("${If} $Approximate == 2")[0]
        self.assertNotIn("$CurrentApproximate", head)
        self.assertIn(marker, maintenance)
        refresh = maintenance.index("Call Refresh98Supplement")
        self.assertLess(maintenance.index(marker), maintenance.index("${If} $Approximate == 2"))
        self.assertLess(maintenance.index("${If} $Approximate == 2"), maintenance.index("Call Supplement98Current"))
        self.assertLess(maintenance.index("Call Supplement98Current"), refresh)
        self.assertLess(refresh, maintenance.index(write2))
        branch = maintenance[refresh:maintenance.index(write2)]
        self.assertIn("${If} ${Errors}", branch)
        self.assertIn("Abort", branch)
        self.assertIn("SetErrorLevel 3", branch)
        self.assertNotIn("Write", branch)
        function = self.desktop.split("Function Refresh98Supplement")[1].split("FunctionEnd")[0]
        body, labels = function.split("  refresh_swap_back:", 1)
        for name in ("../build/WKW120.VXD", "../build/W120/WKW120.SYS",
                     "../build/W120/WKW1209.SYS", "../build/RDCCNG.SYS",
                     "../build/detect/WKD*.SYS"):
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
        # The installed Info lock check precedes recovery so a refusal
        # leaves an interrupted swap as it was (record 0170).
        info_guard_start = base.index("!insertmacro CloseInfo")
        info_guard_end = base.index("info_replaceable:")
        self.assertLess(info_guard_start, info_guard_end)
        self.assertLess(info_guard_end, first)
        self.assertIn(
            "    StrCpy $0 20\n    info_try_open:\n    ClearErrors\n"
            r'    FileOpen $1 "$INSTDIR\INFO.EXE" a' "\n"
            "    IfErrors 0 info_opened\n    IntOp $0 $0 - 1\n    StrCmp $0 0 info_locked\n"
            "    Sleep 250\n    Goto info_try_open\n    info_opened:\n",
            base[info_guard_start:info_guard_end])
        # The upgrade's checks write nothing (record 0177, section 5), so
        # recovery follows them and comes before the first step that writes
        # and can abort.
        writes = ("Call UpgradeUninstaller", "Call Upgrade95Vxd", "Call Winmm95Commit",
                  "Call RefreshDesktopTools", "Call RemoveDeselectedComponents")
        def recovered_first(text):
            at = text.index("Call Recover98Supplement")
            return (text.index("Call PreflightUpgrade") < at
                    and all(at < text.index(step) for step in writes))
        self.assertTrue(recovered_first(base))
        self.assertEqual(base.count("Call Recover98Supplement"), 1)
        # Mutation: recovery after the uninstaller's refresh is caught.
        moved = base.replace("    Call Recover98Supplement\n", "", 1).replace(
            "    Call UpgradeUninstaller\n", "    Call UpgradeUninstaller\n    Call Recover98Supplement\n", 1)
        self.assertFalse(recovered_first(moved))
        recover = self.desktop.split("Function Recover98Supplement")[1].split("FunctionEnd")[0]
        live = recover.index(r'IfFileExists "$SYSDIR\WKW120\*.*" recover_live')
        kept = recover.index(r'IfFileExists "$SYSDIR\WKW120.OLD\WKW120.VXD" 0 recover_done')
        back = recover.index(r'Rename "$SYSDIR\WKW120.OLD" "$SYSDIR\WKW120"')
        self.assertLess(live, back)
        self.assertLess(kept, back)
        # The only file recovery deletes is the second VxD name, after the
        # folder's name is flushed (record 0179, section 3.4).
        deletes = [line.strip() for line in recover.splitlines() if line.strip().startswith("Delete")]
        self.assertEqual(deletes, ['Delete "${W120SIDE}"'])
        side = recover.index('Delete "${W120SIDE}"')
        flushes = [m.start() for m in re.finditer(r'!insertmacro FlushSetupKey "System"', recover)]
        self.assertEqual(len(flushes), 2)
        self.assertTrue(all(at < side for at in flushes))
        # A swap cut off after its second rename: WKW120.OLD is removed only
        # beside a whole live set; otherwise refused, naming the remedy.
        after = recover.split("  recover_live:")[1]
        removal = after.index(r'RMDir /r "$SYSDIR\WKW120.OLD"')
        check = ('  StrCpy $Wdm120ExtraOk 1\n  Call Supplement98Current\n  StrCpy $Wdm120ExtraOk ""\n'
                 '  IfErrors recover_refused\n')
        self.assertLess(after.index(check), removal)
        # The staging folder of a cut-off refresh goes last.
        self.assertEqual(re.findall(r"^ +(RMDir .*)$", recover, re.M),
                         [r'RMDir /r "$SYSDIR\WKW120.OLD"', r'RMDir /r "$SYSDIR\WKW120.NEW"'])
        self.assertGreater(recover.index(r'RMDir /r "$SYSDIR\WKW120.NEW"'), side)
        # One rule under either name: nothing but this kit's files in place
        # leads to the removal.
        self.assertEqual(after[:removal].count("Call Supplement98Current"), 1)
        refused = after.split("  recover_refused:")[1].split("  recover_unnamed:")[0]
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
        after = base[static_write:base.index("  rollback:")]
        self.assertNotIn("failed", after)
        self.assertLess(after.index("StrCpy $Wdm95FilesWritten 1"),
                        after.index('WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1'))
        rollback = base.split("  rollback:")[1].split("  failed:")[0]
        self.assertIn('${If} $Wdm95FilesWritten == 1\n        DeleteRegValue HKLM "${ARP}" "Wdm600Files"',
                      rollback)
        self.assertLess(rollback.index('DeleteRegValue HKLM "${ARP}" "Wdm600Files"'),
                        rollback.index('DeleteRegKey /ifempty HKLM "${ARP}"'))
        # Only an absent key or value lets rollback reach the file deletes.
        unreg, companion = rollback.rsplit('${OrIf} $LevelSystem == "WIN95R2"', 1)[1].split(
            '    StrCpy $BaseCheckingVxdRemoval ""\n', 1)
        commands = [line.strip() for line in unreg.splitlines()
                    if line.strip() and not line.lstrip().startswith(";")]
        # Only the kit's own registration, under either of its two names
        # (record 0177, section 6), is removed.
        self.assertEqual(commands, [
            "ClearErrors",
            'ReadRegStr $0 HKLM "${VXD}" "StaticVxD"',
            'StrCmp $0 "" win95_verify_unregistered',
            'StrCmp $0 "$INSTDIR\\WINWDM.386" win95_delete_vxd',
            'StrCmp $0 "$INSTDIR\\WINWDMB.386" 0 win95_unreg_uncertain',
            "win95_delete_vxd:",
            "ClearErrors",
            'DeleteRegValue HKLM "${VXD}" "StaticVxD"',
            "IfErrors 0 +2",
            "ClearErrors",
            "win95_verify_unregistered:",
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
            '!insertmacro FlushSetupKey "System" win95_unreg_uncertain',
            "${EndIf}",
        ])
        self.assertEqual(companion.split(), """
            !ifdef L95 | LNT4
            ${If} $Target == "6.00"
              Call Wdm600CngPath
              Call Wdm600CngRemove
              IfErrors recovery_failed
              DeleteRegKey /ifempty HKLM "${ARP}"
            ${EndIf}
            !endif
        """.split())
        failed, recovery = base.split("  failed:\n", 1)[1].split("  recovery_failed:\n", 1)
        self.assertIn(r'Delete "$INSTDIR\${DESKTOP_RECEIPT}"', failed)
        recovery = recovery.split("  flush_failed:", 1)[0]
        self.assertNotIn(r'Delete "$INSTDIR', recovery)
        self.assertIn('Abort "Setup could not finish repairing the kit.', recovery)
        self.assertLess(base.index("win95_unreg_uncertain:"), base.index("  failed:"))
        # Removal takes the record and any side folders away.
        for name in ("RemoveKitRecords", "DefineRemove98Supplement"):
            body = self.desktop.split(f"!macro {name}")[1].split("!macroend")[0]
            self.assertIn('DeleteRegValue HKLM "${ARP}" "Wdm600Files"', body)
        removal = self.desktop.split("!macro DefineRemove98Supplement")[1].split("!macroend")[0]
        for side in ("NEW", "OLD"):
            self.assertIn(rf'RMDir /r "$SYSDIR\WKW120.{side}"', removal)


def unsettled_steps(desktop, kmdf, upgrade):
    """The steps on NT 4.0 that add to the SYSTEM hive without its flush and the volume's right after."""
    faults = []
    for step in ("host register /setup' $0\n    IfErrors rollback\n",
                 "NTSVC.EXE\" install' $0\n    IfErrors rollback\n", "early auto' $0\n"):
        if desktop.count(step) != 1 or not desktop.split(step)[1].startswith("    Call SettleSystemHive\n"):
            faults.append(step.split("'")[0])
    if ("      Call SettleSystemHive\n    ${EndIf}\n    StrCmp $KeptBaseRegistration 1 kit_service_ready\n") not in desktop:
        faults.append("the base section's levels")
    if "  Call KmdfInstall\n  Call SettleSystemHive\n" not in kmdf:
        faults.append("KmdfInstall")
    levels = desktop.split("Function SaveMaintenanceLevels\n")[1].split("FunctionEnd")[0]
    if "  Call SettleSystemHive\n  Return\n  failed:\n    Call RestoreWdm95Choice\n    Call MaintenanceFailed\n" not in levels:
        faults.append("SaveMaintenanceLevels")
    if "Function MaintenanceFailed\n  Call SettleSystemHive\n" not in desktop:
        faults.append("MaintenanceFailed")
    for name, call in (("un.onUninstSuccess", "un."), ("un.onUninstFailed", "un."), (".onInstFailed", "")):
        if f"  Call {call}SettleSystemHive\n" not in desktop.split(f"Function {name}\n")[1].split("FunctionEnd")[0]:
            faults.append(name)
    for step in ('InitCommonLogValues "${HOSTKEY}"\n    ', "  rollback:\n    Call RestoreWdm95Choice\n    "):
        if step + "Call SettleSystemHive\n" not in desktop:
            faults.append(step.strip())
    for step in ("early restore' $0\n      ", 'RMDir /REBOOTOK "$INSTDIR\\HOST"\n  ', 'RMDir /REBOOTOK "$INSTDIR"\n  '):
        if step + "Call un.SettleSystemHive\n" not in desktop:
            faults.append(step.strip())
    for name in ("HostSideOn", "HostSideOff"):
        named = upgrade.split(f"Function {name}\n")[1].split("FunctionEnd")[0]
        written = named.rindex('WriteRegExpandStr ${UPGRADE_HROOT} "${HOSTKEY}" "ImagePath"')
        if "  Call SettleSystemHive\n" not in named[written:]:
            faults.append(name)
    body = upgrade.split("Function ${prefix}SettleSystemHive\n")[1].split("FunctionEnd")[0]
    hive = body.find('!insertmacro FlushSetupKey "System" unsettled')
    volume = body.find('!insertmacro FlushSetupVolume "$WINDIR" unsettled')
    if not 0 <= hive < volume or "SetErrors" in body or "Abort" in body:
        faults.append("SettleSystemHive")
    return faults


class SystemHive(TestCase):
    def test_each_step_settles_the_hive(self):
        sources = [(INSTALLER / name).read_text(encoding="ascii").replace("\r\n", "\n")
                   for name in ("desktop.nsi", "setup_kmdf.nsh", "setup_upgrade.nsh")]
        self.assertEqual(unsettled_steps(*sources), [])
        # Each call left out in turn is found.
        found = 0
        for i, source in enumerate(sources):
            for call in re.finditer(r"  Call (?:un\.)?SettleSystemHive\n", source):
                altered = list(sources)
                altered[i] = source[:call.start()] + source[call.end():]
                found += bool(unsettled_steps(*altered))
        self.assertEqual(found, 17)
        altered = sources[2].replace('    !insertmacro FlushSetupVolume "$WINDIR" unsettled\n', "")
        self.assertEqual(unsettled_steps(sources[0], sources[1], altered), ["SettleSystemHive"])


if __name__ == "__main__":
    if sys.argv[1:] == ["--storage-source"]:
        storage_source()
    elif sys.argv[1:] == ["--maintenance-source"]:
        storage_source(maintenance=True)
    else:
        main(argv=sys.argv[:1])
